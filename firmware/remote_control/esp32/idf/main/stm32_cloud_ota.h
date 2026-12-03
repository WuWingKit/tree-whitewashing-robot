static uint32_t otaPackageWord(const uint8_t *p) {
    return p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}

static bool waitIap(uint32_t previous,uint8_t type,uint16_t seq,int16_t command,uint32_t timeout) {
    const uint32_t start=millis();
    do {
        receiveSTM();
        if(iapReplyCount!=previous && iapReply.type==type &&
           (type!=STM32_IAP_ACK || (iapReply.seq==seq && iapReply.left==command))) return true;
        delay(1);
    } while(fresh(millis(),start,timeout));
    return false;
}

static void sendIap(uint8_t type,uint16_t seq,uint32_t value) {
    writeFrame(rc_frame_t{type,seq,(int16_t)value,(int16_t)(value>>16)});
}

static bool iapWrite(uint8_t type,uint16_t seq,uint32_t value,uint32_t timeout) {
    const uint32_t previous=iapReplyCount;
    sendIap(type,seq,value);
    return waitIap(previous,STM32_IAP_ACK,seq,type,timeout) && iapReply.right==1;
}

static bool fetchStmImage(const OtaJob &job,uint8_t *image) {
    auto h=client();
    if(!h) return false;
    const String url=baseUrl+"/api/v1/device/ota/"+job.id;
    esp_http_client_set_url(h,url.c_str());
    uint32_t offset=0;
    const uint32_t started=millis();
    if(esp_http_client_open(h,0)==ESP_OK && esp_http_client_fetch_headers(h)==job.size &&
       esp_http_client_get_status_code(h)==200) {
        while(offset<job.size && fresh(millis(),started,15000)) {
            sendFrame(RC_STOP);
            if(!cloudOutputsStopped()) break;
            const size_t amount=min((size_t)(job.size-offset),(size_t)2048);
            const int got=esp_http_client_read_response(h,(char*)image+offset,amount);
            if(got<=0 || (size_t)got>amount) break;
            offset+=(uint32_t)got;
        }
    }
    bool ok=offset==job.size && esp_http_client_is_complete_data_received(h);
    esp_http_client_cleanup(h);
    if(!ok) return false;
    uint8_t raw[32];
    char hex[65];
    if(mbedtls_sha256(image,job.size,raw,0)!=0) return false;
    for(unsigned i=0;i<sizeof raw;++i) snprintf(hex+2*i,3,"%02x",raw[i]);
    return !strcmp(hex,job.sha);
}

static const char *transferStmImage(const OtaJob &job,const uint8_t *image) {
    if(job.size<STM32_OTA_HEADER_SIZE || memcmp(image,STM32_OTA_PACKAGE_MAGIC,8))
        return "Invalid STM32 package";
    const uint32_t sizeA=otaPackageWord(image+8), crcA=otaPackageWord(image+12);
    const uint32_t sizeB=otaPackageWord(image+16), crcB=otaPackageWord(image+20);
    if(sizeA<1024 || sizeB<1024 || sizeA>STM32_APP_MAX || sizeB>STM32_APP_MAX ||
       sizeA+sizeB+STM32_OTA_HEADER_SIZE!=job.size) return "Invalid STM32 image sizes";
    const uint8_t *dataA=image+STM32_OTA_HEADER_SIZE,*dataB=dataA+sizeA;
    if(!stm32_ota_vectors_valid(STM32_SLOT_A,sizeA,otaPackageWord(dataA),otaPackageWord(dataA+4)) ||
       !stm32_ota_vectors_valid(STM32_SLOT_B,sizeB,otaPackageWord(dataB),otaPackageWord(dataB+4)) ||
       stm32_ota_crc32(dataA,sizeA)!=crcA || stm32_ota_crc32(dataB,sizeB)!=crcB)
        return "STM32 slot vectors or CRC mismatch";
    if(!stm32IapLive() || !mcuIapConfirmed || !cloudOutputsStopped())
        return "STM32 not ready for maintenance";
    const uint8_t target=mcuIapSlot==1?2:1;
    const uint16_t generation=mcuIapGeneration+1;
    const uint8_t *data=target==1?dataA:dataB;
    const uint32_t length=target==1?sizeA:sizeB, crc=target==1?crcA:crcB;
    bool hello=false, sentEnter=false, heardLoader=false;
    rc_frame_t lastHello{};
    uint32_t lastEnter=0;
    const uint32_t started=millis();
    while(!hello && fresh(millis(),started,5000)) {
        const uint32_t now=millis();
        // The running app can miss an ENTER frame while servicing USB.
        // Repeat only while it still reports the expected, stopped app slot.
        if(!sentEnter || (!fresh(now,lastEnter,150) && stm32IapLive() && mcuIapConfirmed &&
                         mcuIapSlot!=target && mcuIapGeneration==(uint16_t)(generation-1) &&
                         cloudOutputsStopped())) {
            sendFrame(RC_STOP);
            sendFrame(STM32_IAP_ENTER,STM32_OTA_ENTER_KEY,STM32_OTA_VERSION);
            sentEnter=true;lastEnter=now;
        }
        const uint32_t previous=iapReplyCount;
        sendIap(STM32_IAP_HELLO,0,0);
        if(waitIap(previous,STM32_IAP_HELLO,0,0,40)) {
            heardLoader=true;lastHello=iapReply;
            hello=iapReply.left==target && iapReply.right==STM32_OTA_VERSION && iapReply.seq==generation;
        }
    }
    if(!hello) {
        if(!heardLoader) return "No response from STM32 OTA loader";
        static char mismatch[98];
        snprintf(mismatch,sizeof mismatch,"STM32 loader slot/gen/proto %d/%u/%d expected %u/%u/%u",
                 lastHello.left,lastHello.seq,lastHello.right,target,generation,STM32_OTA_VERSION);
        return mismatch;
    }
    if(!iapWrite(STM32_IAP_BEGIN,0,length,4500)) return "STM32 slot erase failed";
    for(uint32_t offset=0;offset<length;offset+=4) {
        const uint32_t word=otaPackageWord(data+offset);
        if(!fresh(millis(),started,90000) ||
           (!iapWrite(STM32_IAP_DATA,offset/4,word,28) && !iapWrite(STM32_IAP_DATA,offset/4,word,100)))
            return "STM32 flash write failed";
    }
    if(!iapWrite(STM32_IAP_COMMIT,0,crc,2500)) return "STM32 CRC verification failed";
    if(reportOta(job.id,"rebooting")!=204) return "Could not report STM32 trial boot";
    sendIap(STM32_IAP_BOOT,0,0);
    const uint32_t rebooted=millis();
    while(fresh(millis(),rebooted,13000)) {
        sendFrame(RC_STOP);
        if(cloudOutputsStopped() && stm32IapLive() &&
           mcuIapSlot==target && mcuIapGeneration==generation) {
            if(mcuIapConfirmed) {
                for(unsigned attempt=0;attempt<3;++attempt)
                    if(reportOta(job.id,"confirmed")==204) return nullptr;
                return "STM32 committed but cloud confirmation failed";
            }
            writeFrame(rc_frame_t{STM32_IAP_CONFIRM,generation,STM32_OTA_ENTER_KEY,STM32_OTA_VERSION});
        }
        delay(60);
    }
    return "STM32 trial did not confirm and will roll back";
}

static const char *updateStm32(const OtaJob &job) {
    uint8_t *image=(uint8_t*)heap_caps_malloc(job.size,MALLOC_CAP_SPIRAM);
    if(!image) return "No memory for STM32 OTA package";
    const char *error=fetchStmImage(job,image)?transferStmImage(job,image):"STM32 package download or SHA-256 failed";
    heap_caps_free(image);
    return error;
}
