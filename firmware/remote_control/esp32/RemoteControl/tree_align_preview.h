#pragma once
#include "src/rc_tree_align_preview.h"

static rc_align_samples_t alignSamples[3];
static uint32_t alignStoppedAt=0;
static bool alignStopped=false;

static void alignObserve(uint32_t now) {
    const bool stationary=mcuLive() && !mcuEstop && !otaLocked && !sprayOwnsControl() &&
        !testBusy() && !upperMask && !mcuUpperMask && !leftDuty && !rightDuty && !mcuLeft && !mcuRight &&
        wheelModeSeen && wheelMode==RC_WHEEL_CLOSED_LOOP && !wheelFault &&
        now-wheelModeAt<500u && now-wheelSpeedAt[0]<350u && now-wheelSpeedAt[1]<350u &&
        !wheelSpeed[0] && !wheelSpeed[1] && !wheelSpeed[2] && !wheelSpeed[3];
    if(!stationary) {
        alignStopped=false;
        for(auto &window:alignSamples) window.count=0;
        return;
    }
    if(!alignStopped) {
        alignStopped=true;
        alignStoppedAt=now;
    }
    for(unsigned i=0;i<3;++i) {
        const RangeSample &sample=ranges[i];
        rc_align_sample(&alignSamples[i],now,sample.seq,sample.at,sample.mm,
                        sample.seen && sample.status==0 && now-sample.at<=now-alignStoppedAt);
    }
}

static void alignPreviewRequest() {
    long channel,diameter,bias,remaining,reserve,radius;
    long afterSeq=0;
    const bool afterTarget=server.hasArg("after_seq");
    if(!numberArg("tof_id",0,2,channel) || !numberArg("diameter_mm",25,32,diameter) ||
       (diameter!=25 && diameter!=32) || !numberArg("bias_mm",-100,100,bias) ||
       !numberArg("remaining_mm",0,150,remaining) || !numberArg("reserve_mm",1,110,reserve) ||
       !numberArg("min_radius_mm",1,5000,radius) ||
       (afterTarget && !numberArg("after_seq",0,65535,afterSeq))) {
        reply(400,"{\"decision\":\"invalid_parameters\",\"motion_authorized\":false}");
        return;
    }
    const uint32_t now=millis();
    if(!alignStopped || now-alignStoppedAt<330u) {
        reply(200,"{\"decision\":\"vehicle_not_stationary\",\"motion_authorized\":false}");
        return;
    }
    const rc_align_samples_t &samples=alignSamples[channel];
    if(afterTarget && !rc_align_samples_after(&samples,(uint16_t)afterSeq)) {
        reply(200,"{\"decision\":\"waiting_target_samples\",\"motion_authorized\":false}");
        return;
    }
    const rc_align_plan_t plan=rc_align_preview(&samples,now,(unsigned)diameter,(int)bias,
        (unsigned)remaining,(unsigned)reserve,(unsigned)radius);
    const char *const decisions[]={"insufficient_data","in_band","adjust_left","adjust_right","reenter"};
    String body=String("{\"motion_authorized\":false,\"decision\":\"")+decisions[plan.decision]+
        "\",\"tof_id\":"+String(channel)+",\"sample_count\":"+String(samples.count);
    if(plan.decision!=RC_ALIGN_NEED_DATA) {
        body+=",\"sample_seq\":"+String(samples.seq[2])+",\"median_mm\":"+String(plan.median_mm,2)+
              ",\"nominal_front_mm\":"+String(plan.target_mm,2)+",\"error_mm\":"+String(plan.error_mm,2)+
              ",\"turn_radius_mm\":"+(plan.radius_mm?String(plan.radius_mm,2):String("null"));
    }
    reply(200,body+"}");
}
