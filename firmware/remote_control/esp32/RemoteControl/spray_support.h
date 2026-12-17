#pragma once

static const uint32_t SPRAY_ACTIVE_LEASE_MS=800, SPRAY_CAL_LEASE_MS=8000, SPRAY_HOLD_LEASE_MS=280;
static const uint32_t SPRAY_ENTER_RETRY_MS=150, SPRAY_ENTER_TIMEOUT_MS=1400;
static uint32_t sprayToken=0,sprayWebAt=0,sprayMcuAt=0,sprayWebSeq=0;
static uint16_t sprayFlags=0,sprayAck=0,sprayEnterSeq=0,sprayPending=0,sprayJogHz=0;
static uint32_t sprayEnterAt=0,sprayEnterSentAt=0;
static uint16_t sprayEnterFailedSeq=0;
static uint8_t sprayResult=0,sprayReason=0,sprayPendingOp=0,sprayConfig=0;
static uint32_t sprayHoldAt=0;
static bool sprayHeld=false;
static uint32_t sprayStopAt=0;
static bool sprayStopPending=false;
static int32_t sprayPosition=0,sprayHigh=0;
static bool spraySeen=false,sprayEntering=false,sprayWaiting=false;
static uint16_t sprayLimits=0;
static uint32_t sprayLimitsAt=0;
static bool sprayLimitsSeen=false;
static uint8_t sprayWorkPercent=100;
static int32_t sprayWorkEnd=0;

static uint32_t treeAt=0,treeStartAt=0;
static uint16_t treeFlags=0,treeDistance=0,treeRoll=0;
static uint32_t profileAt=0;
static uint16_t savedOpen=0,savedClose=0,jobHz=0;
static bool profileLive(){return profileAt && millis()-profileAt<900u;}
static bool treeOwner=false,treeSeen=false;
static bool demoPrepare=false,demoDual=false;
#ifdef TREE_CAMERA_STM32_HUB
static const char *treeStopDetail="";
static uint32_t treePreview,treeCameraAt;
static bool treeFront;
static uint16_t demoMs[3]={1000,1000,3000},demoPwm[3]={200,200,200};

static int16_t treeVisual=999;
/* Camera numbers in vision stats are 1-based. LAN slots are 0-based.
 * A blank decoded image is valid between stations. A stale buffer isn't. */
static int16_t treeObservation(const brown_vision_stats_t &v,uint32_t now,bool parked) {
    if(v.camera!=(treeFront?1:2))return 999;
    // Use capture time, never HTTP round trip or repeated JPEG reads.
    if(!v.frame_valid || !rc_visual_in_window(v.source_at_ms,treeCameraAt,now,parked))return 997;
    if(v.ambiguous || !v.width)return 999;
    if(!v.candidates)return treeFront?2998:998;
    if(!v.detection_valid || v.candidates!=1 || (v.incomplete&BROWN_INCOMPLETE_GROWTH))return 999;
    if(treeFront){
        // Match the already rotated v0.7.57 LAN display.
        int x=((int)v.width-2*(int)v.x-(int)v.w)*500/(int)v.width;
        if(!v.horizontal_reliable && !(v.x<=2 && x>=300))return 999;
        return (int16_t)(2000+x);
    }
    if(!v.center.valid || v.center.sequence!=v.last_frame)return 999;
    if(v.center.exact)return v.center.error_permille;
    return v.center.direction_only && v.center.direction_sign<0?-498:999;
}
static bool treeCameraRelay() {
    // STM32 enters MEASURE (13) only after commanding a stop.
    const unsigned phase=treeFlags&255;
    const bool preview=renewLanPreview(treePreview,treeFront?0:1);
    /* The start alignment always uses the work camera. Switch while
       parked at READY, then switch back only after STM32 confirms exit. */
    const bool wantFront=demoDual && (phase==16 || phase==20 || phase==21);
    if(!sprayWaiting && ((wantFront && !treeFront) ||
       (treeFront && (phase==13 || (demoDual && phase==17))))){
        const int slot=wantFront?0:1;
        if(!preview || cameras_select(slot,0)!=ESP_OK)return false;
        treeFront=wantFront;treeCameraAt=millis();treeVisual=999;
        portENTER_CRITICAL(&lanPreviewMux);
        lanPreview.camera=slot;
        portEXIT_CRITICAL(&lanPreviewMux);
        brown_vision_select(slot+1);
    }
    if((phase>=5 && phase<=8) || phase==12 || phase==15 || phase==16){
        treeVisual=999;sendFrame(RC_TREE_FRAME,999,0);return true;
    }
    if(!preview)return false;
    brown_vision_stats_t v{};brown_vision_stats(&v);
    const uint32_t now=millis();
    treeVisual=treeObservation(v,now,phase==4 || phase==19);
    uint8_t kind=RC_TREE_FRAME;
    if(phase==4 || phase==19)kind=RC_TREE_PARKED;
    else if(now-v.source_at_ms>=RC_VISUAL_CENTER_FRESH_MS)kind=RC_TREE_SLOW;
    sendFrame(kind,treeVisual,(int16_t)v.last_frame);
    return true;
}
#endif
static uint8_t sprayState() {return sprayFlags&RC_SPRAY_STATE_MASK;}
static bool sprayLive() {return spraySeen && (uint32_t)(millis()-sprayMcuAt)<MCU_LEASE_MS;}
static bool sprayResumable() {return (sprayFlags&RC_SPRAY_RESUME_SUPPORTED)!=0;}
static bool sprayAutonomous() {return (sprayConfig&RC_SPRAY_CFG_AUTONOMOUS)!=0;}
static bool sprayCalibration() {return sprayState()==1 || sprayState()==8;}
static bool sprayHoming() {
    return (sprayState()>=10 && sprayState()<=13) ||
           (sprayWaiting && sprayPendingOp==RC_SPRAY_AUTO_LIMITS);
}
static bool sprayAutomatic() {
    return (sprayState()>=2 && sprayState()<=7) ||
           (sprayWaiting && (sprayPendingOp==RC_SPRAY_START_DRY || sprayPendingOp==RC_SPRAY_START_WET ||
                            sprayPendingOp==RC_SPRAY_AUTO_DRY || sprayPendingOp==RC_SPRAY_AUTO_WET));
}
static void sprayOperatorStop() {
    sprayStopAt=millis();
    sprayStopPending=true;
    sendFrame(RC_STOP,SPRAY_STOP_OPERATOR);
}
static bool sprayMaintenanceBlocked() {
    return treeOwner || sprayAutomatic() || sprayHoming() || sprayHeld ||
           (sprayCalibration() && (sprayFlags&RC_SPRAY_BUSY));
}
static uint32_t sprayLeaseLength() {
    if(treeOwner)return 1800u;
    return sprayResumable() && !sprayAutomatic()?SPRAY_CAL_LEASE_MS:SPRAY_ACTIVE_LEASE_MS;
}
static bool sprayOwnsControl() {return sprayToken || (spraySeen && sprayState()!=0);}
static void sprayCancelLease() {
    treeOwner=false;sprayToken=0;sprayEntering=false;sprayWaiting=false;sprayHeld=false;
}
static void sprayFailEntry() {
    sprayEnterFailedSeq=sprayEnterSeq;
    sprayCancelLease();
}
static int32_t sprayCounter(const rc_frame_t &frame) {
    const uint32_t bits=((uint32_t)(uint16_t)frame.right<<16)|(uint16_t)frame.left;
    return (int32_t)bits;
}
static void spraySnapshot(const rc_frame_t &frame) {
    if(frame.type==RC_STATUS_TREE_PROFILE) {
        savedOpen=frame.left;savedClose=frame.right;jobHz=frame.seq;profileAt=millis();
    } else if(frame.type==RC_STATUS_TREE) {
#ifdef TREE_CAMERA_STM32_HUB
        // Start a new capture window only on entry to a stationary check.
        if(treeOwner && (((frame.left&255)==4 && ((treeFlags&255)!=4 || treeDistance!=(uint16_t)frame.right)) ||
                          (((frame.left&255)==17 || (frame.left&255)==19) && (treeFlags&255)!=(frame.left&255))))
            treeCameraAt=millis()+((frame.left&255)==19?250u:0u);
#endif
        treeAt=millis();treeSeen=true;treeFlags=(uint16_t)frame.left;
        treeDistance=(uint16_t)frame.right;treeRoll=frame.seq;
    } else if(frame.type==RC_STATUS_SPRAY && (frame.left&RC_SPRAY_STATUS_TAG)) {
        spraySeen=true;sprayMcuAt=millis();
        sprayFlags=(uint16_t)frame.left;sprayAck=frame.seq;
        sprayResult=(uint8_t)frame.right;sprayReason=(uint8_t)((uint16_t)frame.right>>8);
        if(sprayEntering && sprayAck==sprayEnterSeq) {
            if(sprayCalibration() && sprayResult==RC_SPRAY_OK) {
                sprayEntering=false;
                sprayWebAt=sprayMcuAt;
            } else sprayFailEntry();
        }
        if(sprayWaiting && sprayAck==sprayPending) {
            sprayWaiting=false;
            if(sprayAutonomous() && sprayResult==RC_SPRAY_OK &&
               (sprayPendingOp==RC_SPRAY_AUTO_DRY || sprayPendingOp==RC_SPRAY_AUTO_WET))
                sprayCancelLease();
        }
    } else if(frame.type==RC_STATUS_SPRAY_POSITION) {
        sprayPosition=sprayCounter(frame);
    } else if(frame.type==RC_STATUS_SPRAY_CAL) {
        sprayHigh=sprayCounter(frame);sprayJogHz=frame.seq;
    } else if(frame.type==RC_STATUS_SPRAY_CONFIG) {
        sprayConfig=(uint8_t)frame.left;
    } else if(frame.type==RC_STATUS_SLIDE_LIMITS && frame.right==RC_LIMIT_STATUS_TAG) {
        sprayLimits=(uint16_t)frame.left;sprayLimitsAt=millis();sprayLimitsSeen=true;
    } else if(frame.type==RC_STATUS_SPRAY_RANGE && (frame.seq==50 || frame.seq==75 || frame.seq==100)) {
        sprayWorkPercent=(uint8_t)frame.seq;sprayWorkEnd=sprayCounter(frame);
    }
}

#ifdef TREE_CAMERA_STM32_HUB
static String demoTelemetry(){
    const uint32_t now=millis();
    String s=",\"dual_demo\":true,\"device_ms\":"+String(now)+",\"tof\":[";
    for(int i=0;i<3;i++){
        const auto &p=ranges[i];
        if(i)s+=",";
        if(!p.seen){s+="null";continue;}
        s+="["+String(p.mm)+","+String(p.status)+","+String(p.seq)+","+String(now-p.at)+"]";
    }
    const bool gpio=seenUpperGPIO && now-lastUpperGPIO<MCU_LEASE_MS;
    s+="],\"servo_tx\":"+String(mcuServoTxCount)+",\"pump_command\":"+String((sprayFlags&RC_SPRAY_RUNNING_PUMP)?1:0);
    s+=",\"mixer_output\":"+String(gpio?(mcuUpperLatch&RC_UPPER_MIXER?1:0):-1);
    s+=",\"pump_output\":"+String(gpio?(mcuUpperLatch&RC_UPPER_PUMP?1:0):-1);
    return s;
}
#endif
static String sprayJSON() {
    return String("{\"available\":")+(sprayLive() && mcuLive()?"true":"false")+
      ",\"estop\":"+(mcuEstop?"true":"false")+",\"state\":"+String(sprayState())+
      ",\"flags\":"+String(sprayFlags)+",\"position\":"+String(sprayPosition)+
      ",\"high\":"+String(sprayHigh)+",\"jog_hz\":"+String(sprayJogHz)+",\"config\":"+String(sprayConfig)+
      ",\"limits\":{\"available\":"+(sprayLimitsSeen && sprayLive() && millis()-sprayLimitsAt<700u?"true":"false")+
      ",\"flags\":"+String(sprayLimits)+"},\"work_percent\":"+String(sprayWorkPercent)+",\"work_end\":"+String(sprayWorkEnd)+
      ",\"tree\":["+String(treeSeen && millis()-treeAt<600u?1:0)+","+String(treeFlags&255)+","+
      String(treeFlags>>8)+","+String(treeDistance)+","+String(treeRoll)+"]"+
#ifdef TREE_CAMERA_STM32_HUB
      ",\"profile\":["+String(profileLive()?1:0)+","+String(savedOpen)+","+String(savedClose)+","+String(jobHz)+"]"+
      demoTelemetry()+
      ",\"tree_stop\":\""+String(treeStopDetail)+"\""+
      ",\"sight\":["+String(lanPreviewCamera())+","+String(treeOwner?treeVisual:999)+"]"+
      ",\"ranges\":["+String(ranges[0].seen && millis()-ranges[0].at<500 && !ranges[0].status?ranges[0].mm:-1)+","+
      String(ranges[1].seen && millis()-ranges[1].at<500 && !ranges[1].status?ranges[1].mm:-1)+","+
      String(ranges[2].seen && millis()-ranges[2].at<500 && !ranges[2].status?ranges[2].mm:-1)+"]"+
#endif
      ",\"owner\":"+(sprayToken?"true":"false")+
      ",\"enter_failed_seq\":"+String(sprayEnterFailedSeq)+
      ",\"ack\":"+String(sprayAck)+",\"result\":"+String(sprayResult)+",\"reason\":"+String(sprayReason)+
      ",\"servo\":"+String(mcuServoTarget)+",\"wheel_left\":"+String(mcuLeft)+
      ",\"wheel_right\":"+String(mcuRight)+",\"encoders\":"+wheelStatusJSON()+"}";
}
struct SprayReceipt {
    int code;
    uint16_t seq;
    const char *error;
    bool expired;
};

static SprayReceipt sprayCommand(long op,long arg,uint32_t owner,uint32_t seq,int hz=0,int pct=0,bool demo=false) {
    if(op<RC_SPRAY_ENTER || op>RC_TREE_WET ||
       (op==RC_SPRAY_AUTO_LIMITS && (arg || !(sprayConfig&RC_SPRAY_CFG_LIMITS) ||
          !sprayLimitsSeen || millis()-sprayLimitsAt>=700u)) ||
       (op==RC_SPRAY_WORK_PERCENT && arg!=50 && arg!=75 && arg!=100) ||
       (op==RC_SPRAY_RESET_SLIDE && arg)) return {400,0,"限位功能未就绪或参数无效",false};
    if((op>=RC_SPRAY_HOLD_SLIDE && !sprayAutonomous()) ||
       (op==RC_SPRAY_JOG_RATE && !sprayResumable()))
        return {400,0,"参数无效或需要升级台架固件",false};
    if(otaLocked || !mcuLive() || !sprayLive() || mcuEstop)
        return {503,0,"STM32 台架固件未就绪、正在升级或急停已触发",false};
    const uint32_t now=millis();
    if(op==RC_SPRAY_ENTER) {
        const bool resume=sprayResumable() && sprayCalibration();
        if(arg || sprayStopPending || sprayToken || token || mcuArmed || mcuLeft || mcuRight || mcuUpperMask ||
           mcuTestMode || (sprayState()!=0 && sprayState()!=9 && !resume)
#ifdef TREE_CAMERA_STM32_HUB
           || cloudControlActive()
#endif
        ) return {409,0,"已有操控会话，请等待控制权释放后再试",false};
        if(!resume) stopAll();
        do {sprayToken=esp_random()&0x7fffffffu;} while(!sprayToken);
        sprayWebAt=now;sprayWebSeq=0;sprayEntering=true;
        do {sprayEnterSeq=++txSeq;} while(!sprayEnterSeq || sprayEnterSeq==sprayAck);
        sprayEnterAt=sprayEnterSentAt=now;
        sprayEnterFailedSeq=0;
        return {202,sprayEnterSeq,nullptr,false};
    }
    if(!owner || owner!=sprayToken || seq<=sprayWebSeq || now-sprayWebAt>=sprayLeaseLength())
        return {409,0,"台架会话已结束",true};
    if(sprayEntering || (sprayWaiting && op!=RC_SPRAY_HEARTBEAT && op!=RC_SPRAY_EXIT))
        return {409,0,"正在等待 STM32 确认前一条指令",false};
    sprayWebSeq=seq;
    if(op==RC_SPRAY_HEARTBEAT) {
        if((arg!=0 && arg!=1) || sprayState()==0 || sprayState()==9) {
            sprayCancelLease();
            return {409,0,"台架已停止",true};
        }
        sprayWebAt=now;
        if(!arg) sprayHeld=false;
        else if(sprayHeld) sprayHoldAt=now;
        return {200,0,nullptr,false};
    }
    if(treeOwner)return {409,0,"任务中，请使用停止",false};
    if(op==RC_TREE_DRY || op==RC_TREE_WET){
#ifdef TREE_CAMERA_STM32_HUB
        if(!profileLive() || !treeSeen || now-treeAt>=600u || arg<0 || arg>16336 || ((arg&2047)<80 && !(demo && hz && !(arg&2047))) || (arg&2047)>2000 || sprayState()!=1 ||
           !wheelModeSeen || wheelMode!=RC_WHEEL_CLOSED_LOOP || wheelFault || now-wheelModeAt>=600u ||
           lanPreviewCamera()!=((arg&8192)?0:1) || !sprayLimitsSeen || now-sprayLimitsAt>=600u ||
           (sprayLimits&63)!=21 || !(sprayConfig&RC_SPRAY_CFG_STORED) || sprayHeld ||
           (sprayFlags&(RC_SPRAY_BUSY|RC_SPRAY_PAUSED)) || mcuArmed || mcuLeft || mcuRight || mcuUpperMask)
            return {409,0,"检查下限、标定、PID与作业相机",false};
        if(hz && (hz<200 || hz>7200 || (pct!=50 && pct!=75 && pct!=100)))
            return {409,0,"请核对双板版本、频率与行程",false};
        if(!demo)demoDual=false;
        treeFront=(arg&8192)!=0;treePreview=lanPreviewKey();treeCameraAt=now;treeVisual=999;
        treeStopDetail="";treeOwner=true;treeStartAt=sprayWebAt=now;
#else
        return {409,0,"需要相机版",false};
#endif
    }
    if(sprayResumable() && op!=RC_SPRAY_EXIT && (sprayFlags&RC_SPRAY_PAUSED))
        return {409,0,"车端通信正在恢复，请稍后重试",false};
    if(op==RC_SPRAY_HOLD_SLIDE || op==RC_SPRAY_HOLD_SERVO) {
        sprayHeld=true;
        sprayHoldAt=now;
    }
    const bool job=hz && (op==RC_TREE_DRY || op==RC_TREE_WET);
#ifdef TREE_CAMERA_STM32_HUB
    if(job && demo)for(unsigned i=0;i<3;i++)sendFrame((uint8_t)(RC_DEMO_EXIT+i),demoMs[i],demoPwm[i]);
#endif
    const uint16_t command=job?sendFrame((uint8_t)(demo?(demoPrepare?RC_DEMO_PREPARE:RC_DEMO_JOB):(int)RC_TREE_JOB),hz,(arg&0x27ff)|(demo && demoDual?8192:0)|((pct/25-1)<<11)|(op==RC_TREE_WET?16384:0)):
        sendFrame(RC_SPRAY,(int16_t)op,(int16_t)arg);
    if(op==RC_SPRAY_EXIT) sprayCancelLease();
    else {sprayWaiting=true;sprayPending=command;sprayPendingOp=(uint8_t)op;}
    return {202,command,nullptr,false};
}

static void demoGoRequest(){
#ifdef TREE_CAMERA_STM32_HUB
    long owner,seq;
    if(server.header("X-Tree-Bench")!="1"){reply(403,"{}");return;}
    if(!numberArg("token",1,2147483647L,owner) || !numberArg("seq",1,2147483647L,seq) ||
       !treeOwner || !sprayToken || (uint32_t)owner!=sprayToken || (uint32_t)seq<=sprayWebSeq ||
       millis()-sprayWebAt>=1800u || millis()-treeAt>=600u || (treeFlags&255)!=16 ||
       !mcuLive() || otaLocked || mcuEstop || mcuArmed || mcuLeft || mcuRight){reply(409,"{}");return;}
    if(demoDual){
        if(!treeFront || lanPreviewCamera()!=0){reply(409,"{}");return;}
        treeCameraAt=millis();
    }
    sprayWebSeq=(uint32_t)seq;sprayWebAt=millis();
    const uint16_t sent=sendFrame(RC_DEMO_GO);
    reply(202,String("{\"seq\":")+String(sent)+"}");
#else
    reply(409,"{}");
#endif
}
static void sprayRequest() {
    if(server.header("X-Tree-Bench")!="1") {reply(403,"{\"error\":\"local bench header required\"}");return;}
    long op,arg,owner=0,seq=0;
    if(!numberArg("op",RC_SPRAY_ENTER,RC_TREE_WET,op) || !numberArg("arg",-3600,op>=RC_TREE_DRY?16336:7200,arg)) {
        reply(400,"{\"error\":\"参数无效或需要升级台架固件\"}");return;
    }
    if(op!=RC_SPRAY_ENTER &&
       (!numberArg("token",1,2147483647L,owner) || !numberArg("seq",1,2147483647L,seq))) {
        reply(409,"{\"error\":\"台架会话已结束\",\"session_expired\":true}");return;
    }
#ifdef TREE_CAMERA_STM32_HUB
    // Recheck at receipt: a delayed start must not inherit another camera
    // lease or rely on a target that expired after the last browser GET.
    if(op==RC_TREE_DRY || op==RC_TREE_WET){
        long key=0;const bool front=(arg&8192)!=0;
        brown_vision_stats_t v{};brown_vision_stats(&v);
        const uint32_t now=millis();
        const int x2=2*(int)v.width-2*(int)v.x-(int)v.w;
        if(!numberArg("preview_key",1,0x7fffffffL,key) || (uint32_t)key!=lanPreviewKey() ||
           v.camera!=(front?1:2) || !v.frame_valid || !v.detection_valid || v.ambiguous ||
           v.candidates!=1 || !v.width){
            reply(409,"{\"error\":\"未锁定唯一目标或相机会话已改变\"}");return;
        }
        // Only this rejection guarantees that no job has reached sprayCommand.
        if(now-v.source_at_ms>=RC_VISUAL_STILL_MS){
            reply(409,"{\"await_frame\":true,\"error\":\"等待新识别帧\"}");return;
        }
        if(!front && !(arg&2047) && v.center.valid && v.center.exact &&
           (v.center.error_permille<-(int)RC_VISUAL_CENTER_BAND_PERMILLE ||
            v.center.error_permille>(int)RC_VISUAL_CENTER_BAND_PERMILLE)){
            reply(409,"{\"error\":\"起点偏离中线超过 ±5%，请先对准棕色管\"}");return;
        }
        if((v.incomplete&BROWN_INCOMPLETE_GROWTH) ||
           (front ? (x2<v.width || x2*5>9*v.width) :
             (!v.center.valid || !v.center.exact || v.center.sequence!=v.last_frame ||
              (x2-(int)rc_visual_reference_x2(v.width))*500>(int)(v.width*RC_VISUAL_CENTER_BAND_PERMILLE)))){
            reply(409,"{\"error\":\"启动前目标或相机会话已变化，请重新确认\"}");return;
        }
    }
#endif
    long hz=0,pct=0,demo=0;
    if((op==RC_TREE_DRY || op==RC_TREE_WET) && (server.hasArg("hz") || server.hasArg("pct")) &&
       (!numberArg("hz",200,7200,hz) || !numberArg("pct",50,100,pct) || pct%25)){
        reply(400,"{\"error\":\"频率或行程无效\"}");return;
    }
    if(server.hasArg("demo") && (!numberArg("demo",0,1,demo) ||
       (demo && (!hz || (arg&8192) || (op!=RC_TREE_DRY && op!=RC_TREE_WET))))){
        reply(400,"{}");return;
    }
#ifdef TREE_CAMERA_STM32_HUB
    if(demo){
        if(treeOwner){reply(409,"{}");return;}
        long prepare=0,dual=0;
        if(!numberArg("prepare",0,1,prepare) ||
           (server.hasArg("dual") && (!numberArg("dual",0,1,dual) || (dual && (!prepare || (arg&2047)))))){reply(400,"{}");return;}
        uint16_t ms[3],pwm[3];
        for(unsigned i=0;i<3;i++){
            long t,duty;const String suffix=String(i);
            if(!numberArg(("ms"+suffix).c_str(),i==2?100:0,10000,t) ||
               !numberArg(("pwm"+suffix).c_str(),10,RC_MAX_DUTY,duty)){reply(400,"{}");return;}
            ms[i]=(uint16_t)t;pwm[i]=(uint16_t)duty;
        }
        if(!prepare && !(arg&2047) && (ms[0] || ms[1])){
            reply(400,"{\"error\":\"原地作业禁止行驶\"}");return;
        }
        for(unsigned i=0;i<3;i++){demoMs[i]=ms[i];demoPwm[i]=pwm[i];}
        demoPrepare=prepare!=0;demoDual=dual!=0;
    }
#endif
    const SprayReceipt receipt=sprayCommand(op,arg,owner,seq,hz,pct,demo!=0);
    if(receipt.error) {
        reply(receipt.code,String("{\"error\":\"")+receipt.error+"\""+
              (receipt.expired?",\"session_expired\":true":"")+"}");
    } else if(op==RC_SPRAY_HEARTBEAT) reply(200,sprayJSON());
    else if(op==RC_SPRAY_ENTER)
        reply(202,String("{\"token\":")+String(sprayToken)+",\"seq\":"+String(receipt.seq)+"}");
    else reply(202,String("{\"seq\":")+String(receipt.seq)+"}");
}

static bool sprayRelay(uint32_t now) {
    if(sprayStopPending) {
        if(now-sprayStopAt>=1600u || (sprayLive() && (sprayState()==0 || sprayState()==9)))
            sprayStopPending=false;
        else {sendFrame(RC_STOP,SPRAY_STOP_OPERATOR);return true;}
    }
#ifdef TREE_CAMERA_STM32_HUB
    if(treeOwner) {
        if(!sprayWaiting && (sprayResult!=RC_SPRAY_OK || sprayState()==9 || !sprayState())){
            sprayCancelLease();return true;
        }
        if(!mcuLive() || !sprayLive() || now-treeAt>=600u || mcuEstop || otaLocked ||
           now-sprayWebAt>=1800u || (sprayWaiting && now-treeStartAt>900u)) {
            treeStopDetail=mcuEstop?"急停已触发":otaLocked?"正在升级":!mcuLive()?"主控通信超时":
                !sprayLive()?"台架反馈超时":now-treeAt>=600u?"单株状态超时":
                now-sprayWebAt>=1800u?"网页监护心跳超时":"启动回执超时";
            sprayOperatorStop();sprayCancelLease();return true;
        }
        if(!treeCameraRelay()){treeStopDetail="作业相机会话中断";sprayOperatorStop();sprayCancelLease();}
        return true;
    }
#endif
    if(sprayAutonomous() && sprayAutomatic()) {
        if(sprayCalibration() && sprayWaiting && now-sprayWebAt>=3000u) sprayCancelLease();
        return true;
    }
    if(!sprayToken) return sprayResumable() && sprayCalibration();
    if(sprayEntering) {
        if(otaLocked || mcuEstop || now-sprayEnterAt>=SPRAY_ENTER_TIMEOUT_MS) {
            sprayFailEntry();
        } else if(now-sprayEnterSentAt>=SPRAY_ENTER_RETRY_MS && mcuLive() && sprayLive() &&
                  !mcuArmed && !mcuLeft && !mcuRight && !mcuUpperMask && !mcuTestMode) {
            // Give STOP a chance to settle before asking the MCU to take the bench lease.
            // Retry the same entry sequence, never any motion command.
            writeFrame(rc_frame_t{RC_SPRAY,sprayEnterSeq,RC_SPRAY_ENTER,0});
            sprayEnterSentAt=now;
        }
        return true;
    }
    const bool active=sprayAutomatic() || sprayHoming();
    if(otaLocked || mcuEstop || (active && (!mcuLive() || !sprayLive())) ||
       now-sprayWebAt>=sprayLeaseLength() ||
       (sprayLive() && (sprayState()==0 || sprayState()==9))) {
        const bool preserve=sprayResumable() && sprayCalibration() && !active && !otaLocked && !mcuEstop;
        sprayCancelLease();
        if(!preserve) sendFrame(RC_STOP,SPRAY_STOP_LINK);
        return true;
    }
    if(sprayHeld && now-sprayHoldAt>=SPRAY_HOLD_LEASE_MS) sprayHeld=false;
    if(mcuLive() && sprayLive())
        sendFrame(RC_SPRAY,RC_SPRAY_HEARTBEAT,sprayHeld?1:0);
    return true;
}
