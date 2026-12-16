#pragma once
// Included inside namespace cloud. One command task owns both transports;
// the main loop remains the only consumer allowed to forward to STM32.
static unsigned cloudFrameInterval(unsigned previous,unsigned spent,unsigned rtt,int status) {
    if(status!=204 || spent>260 || rtt>130) return 350;
    if(spent>145 || rtt>90) return 240;
    return previous>180 ? previous-25 : 155;
}

static void socketLoop(esp_transport_handle_t ws,uint32_t epoch) {
    // Bounded pipeline: matching an echo to our own clock is mandatory.
    // Never wait for the previous RTT before requesting the next sample.
    uint32_t sent[8]={}, written=0, received=0;
    unsigned period=90;
    uint32_t nextAt=millis();
    char frame[1025];
    while(network() && stationEpoch.load()==epoch) {
        const uint32_t now=millis();
        if(written!=received && !fresh(now,sent[received%8],1000)) break;
        if(!before(now,nextAt)) {
            if(written-received>=8) break;
            char msg[16];
            sent[written%8]=now;
            ++written;
            const int n=snprintf(msg,sizeof msg,"%lu",(unsigned long)written);
            if(esp_transport_write(ws,msg,n,90)!=n) break;
            nextAt=now+(localBusy.load()?450:period);
        }
        // Poll separately: the short scheduling interval must not truncate a split header.
        const int available=esp_transport_poll_read(ws,12);
        if(available<0) break;
        if(!available) {delay(1);continue;}
        int n=esp_transport_read(ws,frame,sizeof(frame)-1,100);
        if(n<=0 || !esp_transport_ws_get_fin_flag(ws) ||
           esp_transport_ws_get_read_opcode(ws)!=WS_TRANSPORT_OPCODES_TEXT) break;
        const int len=esp_transport_ws_get_read_payload_len(ws);
        if(len<n || len>1024) break;
        while(n<len) {
            const int part=esp_transport_read(ws,frame+n,len-n,100);
            if(part<=0) return;
            n+=part;
        }
        frame[n]=0;
        cJSON *root=cJSON_ParseWithOpts(frame,nullptr,true);
        if(!root || received==written || field(root,"echo",0,1,INT32_MAX)!=(int)(received+1) ||
           field(root,"grant",-1,0,INT32_MAX)<0 || stationEpoch.load()!=epoch) {
            cJSON_Delete(root);
            break;
        }
        const uint32_t sampled=millis();
        const bool armed=field(root,"grant",0,0,INT32_MAX)>0;
        const bool watch=field(root,"camera",0,0,2) || cJSON_HasObjectItem(root,"spray");
        const unsigned interval=armed?45:(watch?80:180);
        if(interval<period) nextAt=sampled;
        period=interval;
        usingWs.store(true);
        lastPollHttp.store(200);
        const bool maintenance=cJSON_HasObjectItem(root,"ota");
        acceptReply(root,epoch,sampled,sampled-sent[received++%8]);
        cJSON_Delete(root);
        // Give the OTA downloader the command task's TLS memory and socket.
        if(maintenance)break;
    }
}

static void runSocket(uint32_t epoch) {
    const String host=baseUrl.substring(8);
    if(host.indexOf(':')>=0) return;  // custom ports stay on the existing HTTPS client
    auto ssl=esp_transport_ssl_init();
    if(!ssl) return;
    esp_transport_ssl_crt_bundle_attach(ssl,esp_crt_bundle_attach);
    auto ws=esp_transport_ws_init(ssl);
    if(ws) {
        esp_transport_ws_config_t config{};
        config.ws_path="/api/v1/ws/device";
        config.auth=auth.c_str();
        if(esp_transport_ws_set_config(ws,&config)==ESP_OK &&
           esp_transport_connect(ws,host.c_str(),443,2400)==0) {
            socketLoop(ws,epoch);
            ++wireEpoch;
            ++linkDrops;
            usingWs.store(false);
            lastPollHttp.store(0);
            esp_transport_close(ws);
        }
        esp_transport_destroy(ws);
    }
    esp_transport_destroy(ssl);
}
