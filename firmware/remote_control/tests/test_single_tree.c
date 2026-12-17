#include <assert.h>
#include <stdio.h>
#include "rc_control.h"
#include "rc_spray_bench.h"
#define ROBOT_WHEEL_FULL_SCALE_CPS 1200
static rc_control_t control;
static spray_bench_t spray;
static bool partial_hit;
static uint16_t fake_limits, burst, servo_position, servo_last_sent;
static int16_t wheel_cps[4];
static uint8_t wheel_fault;
static uint32_t tick,busy_to;
static int32_t edge_step,steer;
static const uint8_t motor_sides[]={1,1,0,0};
static int32_t wheel_last_edges(unsigned i){return edge_step+(motor_sides[i]?-steer:steer);}
static bool slide(bool a,uint16_t n,uint16_t hz){
    (void)a;burst=n;busy_to=tick+1000u*n/hz;return true;
}
static spray_slide_t state(void){return partial_hit?SPRAY_SLIDE_LIMIT:tick<busy_to?SPRAY_SLIDE_RUNNING:SPRAY_SLIDE_IDLE;}
static bool send_servo(uint16_t p,uint32_t now){(void)now;servo_last_sent=servo_position=p;return true;}
static bool busy(void){return false;}
static void halt(void){busy_to=0;}
static uint16_t limits(void){return fake_limits;}
static uint16_t completed(void){return partial_hit?burst-10:burst;}
static bool homing_first;
static spray_profile_t flash;
static bool save_profile(const spray_profile_t *pr){flash=*pr;return true;}
static const spray_outputs_t spray_io={slide,state,send_servo,busy,halt,save_profile,limits,completed};
#include "../stm32/App/single_tree.h"
enum scenario { DRY, WET, NO_TAIL, LOST_LINK, REPEAT_IMAGE, MISSING_DEPTH, WHEEL_FAULT,
                ESTOP, STOP, EARLY_HIT, STUCK_LOW, BAD_BUS, OVERSHOOT, LOST_LOW,
                REPEAT_RANGE, REPEAT_REAR, TAIL_DROPOUT, REVERSE, BAD_SERVO, BOTH_LIMITS, NO_TARGET, DUP_LINK, DROP_DURING_WET, DROP_DEPART, OVERSPEED,
                FRONT_OK, FAR, NEAR, EXCESS, NO_EDGE, NO_FRONT, BAD_HANDOFF,
                FROZEN_WORK, WRONG_TURN, BAD_DEPTH_UP, FRONT_ECHO_FIRST, BRIEF_BLANK, LATE_WORK_VIEW, LATE_RANGE, STOP_WET, BLOCKED_EXIT, EDGE_START, SLOW_CAMERA, BLIND_COATING, LATE_PARKED, OLD_PARKED, SEEK_DARK, STALE_FRONT, EARLY_FRONT, NEAR_FINAL, UNSTABLE_RANGE, EMPTY_WORK, LOST_TRANSFER, FRONT_DRY, MAX_RIGHT, MAX_LEFT, GAP_FRONT, GAP_WORK, FREEZE_MOVING, GAP_DISCONNECT, GAP_BAD_TARGET, GAP_WRONG_CAMERA };
static int custom_hz,custom_pct,demo_case;
static bool delayed_release,contact_on_return,early_return;
static int16_t normal_depth=128;
static void run(enum scenario s,int travel){
    const bool route=s>=FRONT_OK, dry=s==DRY || s==FRONT_DRY;
    bool turned=false,slowed=false,measured=false;
    unsigned gap=0;
    int accum=0;
    steer=0;tick=0;fake_limits=21;edge_step=0;wheel_fault=0;busy_to=0;servo_position=0;
    partial_hit=false;tree=(struct tree_session){0};
    for(unsigned i=0;i<4;i++)wheel_cps[i]=0;
    rc_control_init(&control,0);
    spray=(spray_bench_t){.stored={travel,1700,2000,false,100,delayed_release?896:0}};
    rc_frame_t enter={RC_SPRAY,1,RC_SPRAY_ENTER,0};
    if(homing_first){
        /* Keep the calibrated jaw pair, remeasure the lift, then simulate a cold boot. */
        spray.stored.travel=travel-128;
        spray_command(&spray,&spray_io,&enter,1500,0);
        rc_frame_t home={RC_SPRAY,2,RC_SPRAY_AUTO_LIMITS,0};
        spray_command(&spray,&spray_io,&home,1500,0);
        for(tick=10;tick<30000u && spray_homing(&spray);tick+=10){
            int physical=spray.position+(tick>=busy_to?spray.slide_delta:0);
            fake_limits=physical<=0?21:physical>=travel?42:0;
            if(tick%100==0){
                rc_frame_t hb={RC_SPRAY,(uint8_t)(3+tick/100),RC_SPRAY_HEARTBEAT,0};
                spray_command(&spray,&spray_io,&hb,1500,tick);
            }
            spray_tick(&spray,&spray_io,false,tick);
        }
        assert(spray.state==SPRAY_CALIBRATE && flash.travel==travel && fake_limits==21);
        assert(flash.opened==1700 && flash.closed==2000 && flash.release_pulses>0);
        spray=(spray_bench_t){.stored=flash};
        tick=busy_to=0;
    }
    spray_command(&spray,&spray_io,&enter,1500,0);
    if(homing_first)assert(spray.release_pulses==flash.release_pulses);
    for(unsigned i=0;i<3;i++)tree_read(i,-1,7,1,0);
    rc_frame_t start={RC_SPRAY,2,dry?RC_TREE_DRY:RC_TREE_WET,dry?6344:200};
    if(route)start.right|=8192;
    if(custom_hz) {
        start.type=RC_TREE_JOB; start.left=(int16_t)custom_hz;
        start.right=(int16_t)(200|(route?8192:0)|(dry?0:16384)|((custom_pct/25-1)<<11));
    }
    if(demo_case){
        start.type=RC_TREE_DEMO_JOB;start.left=3600;start.right=200|2048|(dry?0:16384);
    }
    tree_begin(&start,0);assert(tree_active());
    assert(tree.scale==200 && spray.hz==(demo_case?3600:custom_hz?custom_hz:dry?7200:3600));
    int high_water=0;
    bool wet=false,overlap=false,park_before_low=false,moved=false;
    unsigned last=0,demo_drive_at=0,demo_stop_at=0;
    for(tick=10;tick<115000u && tree_active();tick+=10){
        unsigned d=tree_mm();
        if(s!=STUCK_LOW && spray.position>(delayed_release?800:0))fake_limits=0;
        if(contact_on_return && spray.state==SPRAY_RETURN && spray.slide_delta<0 &&
           spray.position>128 && spray.position<=(early_return?1400:220)){
            fake_limits=17;partial_hit=true;
        }
        if(s!=LOST_LOW && spray.state==SPRAY_DONE)fake_limits=21;
        if(!(tick%100u)){
            uint16_t seq=(uint16_t)(1+tick/100u);
            if((s!=REPEAT_RANGE || tree.phase!=VERIFY) && !(s==BLIND_COATING && tree.phase>=COATING && tree.phase<=PARKING))
                tree_read(0,s==MISSING_DEPTH || (s==BAD_DEPTH_UP && spray.pump) ||
                       (s==LATE_RANGE && tree.phase==VERIFY && tick-tree.since<1650u)?144:
                       s==NEAR_FINAL && tree.phase==VERIFY?108:normal_depth,
                       route && tree.phase>=FRONT && d<175?7:0,seq,tick);
            bool seen=route && tree.phase>=FRONT && s!=NO_FRONT && s!=NO_EDGE &&
                      d>=(s==EARLY_FRONT?12u:100u) && d<146;
            if((s==BLIND_COATING && spray.pump) || (s==BLOCKED_EXIT && tree.phase==COATING))seen=true;
            tree_read(1,s==UNSTABLE_RANGE?(seq%2?201:189):s==MAX_RIGHT?204:s==MAX_LEFT?186:s==EXCESS?210:s==NEAR?189:(s==FAR || s==WRONG_TURN)?201:195,
                      s==BAD_BUS?256:seen?0:7,seq,tick);
            if(s==BLOCKED_EXIT && tree.phase==COATING && (spray.state==SPRAY_OPEN_TOP || spray.state==SPRAY_RETURN)){
                tree_read(1,54,0,seq,tick);
                tree_read(2,249,0,seq,tick);
            }
            bool hit=tree.phase>=DEPART && tree.phase<=PARKING && d>=65 && d<154 && s!=NO_TAIL;
            if(s==EARLY_HIT && tree.phase==DEPART)hit=true;
            if(s==TAIL_DROPOUT && (tree.phase==PASSING || tree.phase==PARKING))hit=false;
            if(s!=REPEAT_REAR || (tree.phase!=PASSING && tree.phase!=PARKING))tree_read(2,hit?195:-1,hit?0:7,seq,tick);
            if(s==BLOCKED_EXIT && tree.phase==COATING && (spray.state==SPRAY_OPEN_TOP || spray.state==SPRAY_RETURN))
                probe[2]=(tree_range_t){seq,249,0,tick,true};
        }
        if(demo_case && tree.phase>=COATING && tree.phase<=PARKING){
            /* Blocked, invalid and stale side probes cannot stop video exit. */
            probe[1]=(tree_range_t){1,54,260,0,true};
            probe[2]=(tree_range_t){1,249,256,0,true};
        }
        if(demo_case==2 && tree.phase==DEPART && tick-tree.since>=600u)control.estop=true;
        if(demo_case==3 && tree.phase==DEPART && tick-tree.since>=600u)
            tree_receive(&(rc_frame_t){RC_STOP,0,0,0},tick);
        if(!(tick%50u)){
            const int16_t error=s==OVERSHOOT?100:(d<9?-160:0);
            rc_frame_t v={RC_TREE_FRAME,(uint16_t)(tick/50u+2u),error,(int16_t)(s==REPEAT_IMAGE?1:tick/250u)};
            if(route){
                if(tree.phase==OPENING || tree.phase==FRONT || tree.phase==SEEK || s==BAD_HANDOFF){
                    v.left=(int16_t)(d>=70 && s!=NO_EDGE?2998:2200+(s==NO_EDGE?0:(int)d*2));
                    if(s==STALE_FRONT)v.right=42;
                }else{
                    v.left=(int16_t)((s==EMPTY_WORK || (s==LOST_TRANSFER && d>172) || d<161)?998:d<170?-498:d<194?-160:0);
                    v.right=(int16_t)(s==FROZEN_WORK?17:tick/250u-12u);
                }
            }
            if(s==FRONT_ECHO_FIRST && tree.phase==FRONT && d>=30)v.left=2270;
            if(s==BRIEF_BLANK && tree.phase==FRONT && d>=15u && !(tick%250u) && !gap)gap=tick;
            if(s==BRIEF_BLANK && gap && tick-gap<450u)v.left=2998;
            if(s==LATE_WORK_VIEW && tree.phase==TRANSFER)v.left=998;
            if(s==EDGE_START && tree.phase==FRONT)v.left=2310;
            if(s==SLOW_CAMERA && (tree.phase==FRONT || tree.phase==TRANSFER))v.type=RC_TREE_SLOW;
            if(tree.phase==VERIFY && s!=OLD_PARKED){
                v.type=RC_TREE_PARKED;
                if(s==LATE_RANGE && tick-tree.since>=350u)v.left=997;
                if(s==LATE_PARKED){
                    if(tick-tree.since<1250u)v.left=997;
                    else v.right=(int16_t)((tree.since+1250u)/250u);
                }
            }
            if((s==SEEK_DARK && tree.phase==SEEK) || (s==BLIND_COATING && tree.phase>=COATING && tree.phase<=PARKING))v.left=997;
            if(s>=GAP_FRONT && !gap && tree.moving &&
               ((s==GAP_WORK && tree.phase==TRANSFER && d>=113u) ||
                (s!=GAP_WORK && tree.phase==FRONT && d>=15u)))gap=tick;
            if(s!=BRIEF_BLANK && gap && (tick-gap<650u || s==FREEZE_MOVING))v.left=997;
            if(gap && tick-gap>=650u && s==GAP_BAD_TARGET)v.left=999;
            if(gap && tick-gap>=650u && s==GAP_WRONG_CAMERA)v.left=0;
            if(s==DUP_LINK && tick>1600)v.seq=34;
            if(s==NO_TARGET)v.left=999;
            if((demo_case!=4 || tree.phase!=DEPART) && (s!=GAP_DISCONNECT || !gap || tick==gap) && (s!=LOST_LINK || tick<1600) && (s!=DROP_DURING_WET || !spray.pump)
                && (s!=DROP_DEPART || tree.phase<DEPART))tree_receive(&v,tick);
            edge_step=control.output[0]?2:0;
            if(demo_case && tree.phase==DEPART)edge_step=0; /* No encoder progress. */
            if(route && tree.phase==TRANSFER && edge_step){
                accum+=control.output[0]-control.output[1];
                steer=accum/20;accum-=steer*20;
                if(s==WRONG_TURN)steer=-steer;
            }else steer=0;
            if(s==REVERSE)edge_step=-edge_step;
            if(s==OVERSPEED && edge_step)edge_step=12;
            for(unsigned j=0;j<4;j++)wheel_cps[j]=(int16_t)(edge_step*20);
            tree_edges(tick,50,0);
        }
        if(s==BAD_SERVO && tree.phase==DEPART)servo_last_sent=0;
        if(s==BOTH_LIMITS)fake_limits=63;
        if(s==WHEEL_FAULT && tree.moving)wheel_fault=2;
        if(s==ESTOP && spray.pump)control.estop=1;
        if((s==STOP && tree.phase==PASSING) || (s==STOP_WET && spray.pump))tree_receive(&(rc_frame_t){RC_STOP,0,0,0},tick);
        spray_guard(&spray,&spray_io,control.estop,tick);
        rc_control_tick(&control,tick);
        if(tree_active())tree_tick(tick);
        if(gap && tick-gap<(s==BRIEF_BLANK?450u:650u))assert(!control.armed && !control.output[0] && !control.output[1] && !spray.pump);
        if(spray.position>high_water)high_water=spray.position;
        if(spray.pump){wet=true;assert(spray.state==SPRAY_ASCEND && !control.armed && !dry);}
        if(control.output[0]){
            moved=true;assert(control.output[0]>0 && control.output[1]>0);
            if(control.output[1]!=control.output[0]){
                assert(tree.phase==TRANSFER);
                if(!turned)assert((control.output[0]>control.output[1])==(s!=NEAR && s!=MAX_LEFT));
                turned=true;
            }
            if(tree.phase==SEEK && control.target[0]==18)slowed=true;
            if(s==SLOW_CAMERA && tree.phase==FRONT)assert(control.target[0]<=10);
            assert(tree.phase!=PASSING && tree.phase!=PARKING && tree.phase!=MEASURE);
            assert(servo_position==1700 && !spray.pump);
            if(spray.state==SPRAY_RETURN)overlap=true;
        }
        if(tree.phase==PARKING && spray.state==SPRAY_RETURN)park_before_low=true;
        if(tree.phase==COATING)assert(s!=MISSING_DEPTH && s!=OVERSHOOT && s!=REPEAT_RANGE);
        if(!demo_case && spray.state==SPRAY_RETURN)assert(!control.armed && !control.output[0] && !control.output[1]);
        if(demo_case && tree.phase==DEPART && control.armed){
            if(!demo_drive_at)demo_drive_at=tick;
            assert(control.target[0]==TREE_DEMO_PWM && control.target[1]==TREE_DEMO_PWM);
        }
        if(demo_drive_at && !control.armed && !demo_stop_at)demo_stop_at=tick;
        if(tree.phase==MEASURE)measured=true;
        last=tree_mm();
    }
    printf("case %d phase %d fault %d travel %u mm time %u ms\n",s,tree.phase,tree.error,last,(unsigned)tick);
    assert(!control.armed && !control.output[0] && !control.output[1] && !spray.pump);
    if(demo_case){
        if(demo_case==1){
            assert(tree.phase==COMPLETE && demo_drive_at && demo_stop_at-demo_drive_at==TREE_DEMO_RUN_MS);
            assert(!overlap && spray.position==0 && spray.state==SPRAY_OFF);
            assert(spray.work_percent==100 && spray.stored.work_percent==100);
            assert(high_water==travel/2 && !tree.moving);
        }else{
            assert(tree.phase==ABORTED);
            assert(tree.error==(demo_case==2?T_SPRAY:demo_case==3?T_STOP:T_LINK));
        }
        return;
    }
    if(s>=GAP_FRONT)assert(gap);
    if(contact_on_return){
        assert(partial_hit);
        if(early_return){assert(tree.phase==ABORTED && tree.error==T_LOW_EARLY);return;}
    }
    if(s==STUCK_LOW)assert(tree.error==T_BASE);
    if(s==LOST_LOW)assert(tree.error==T_RETURN_LOW);
    if(s==BLOCKED_EXIT || s==FRONT_ECHO_FIRST || s==BRIEF_BLANK || s==LATE_WORK_VIEW || s==LATE_RANGE || s==TAIL_DROPOUT || s==REPEAT_REAR || s==BAD_DEPTH_UP || s==EDGE_START || s==SLOW_CAMERA || s==BLIND_COATING || s==LATE_PARKED || s==SEEK_DARK || s==GAP_FRONT || s==GAP_WORK || s==WET || dry || s==FRONT_OK || s==NEAR || s==FAR || s==MAX_LEFT || s==MAX_RIGHT){
        if(route)assert(measured && (slowed || s==FRONT_ECHO_FIRST) && turned==(s==NEAR || s==FAR || s==MAX_LEFT || s==MAX_RIGHT));
        assert(tree.phase==COMPLETE && moved && wet==!dry && !overlap && last>=65 && last<70);
        assert(!park_before_low);
        assert(high_water==travel*(custom_hz?custom_pct:100)/100);
        assert(spray.stored.work_percent==100 && spray.work_percent==100);
        assert(spray.position==0 && spray.state==SPRAY_OFF);
    } else {
        assert(tree.phase==ABORTED && tree.error!=T_OK);
        if(s==EXCESS || s==WRONG_TURN)assert(tree.error==T_CORRECTION);
        if(s==UNSTABLE_RANGE)assert(tree.error==T_RANGE);
        if(s==GAP_DISCONNECT)assert(tree.error==T_LINK);
        if(s==FROZEN_WORK || s==STALE_FRONT || s==FREEZE_MOVING)assert(tree.error==T_FRAME_EXPIRED);
        if(s==BAD_HANDOFF || s==LOST_TRANSFER || s==EMPTY_WORK || s==GAP_BAD_TARGET || s==GAP_WRONG_CAMERA)
            assert(tree.error==T_CAMERA);
        if(s==STOP_WET)assert(wet && tree.error==T_STOP);
        if(s==OLD_PARKED)assert(!wet && tree.error==T_FRAME_EXPIRED);
        if(s==EARLY_HIT || s==NO_TAIL)assert(tree.error==T_TAIL);
    }
}

/* End-to-end staged recording, using the same real state machines. */
/* 7..9: short/long approach, 10: stuck, 11..13: stale/estop/stop,
 * 14: overshoot on trim, 15..18: no-drive boundaries, 19: delayed image
 * after centering, 20: slow approach crosses center, 21: lost acquired target,
 * 22..23: malformed zero-scale requests must not enable the base. */
static void staged_demo(unsigned mode){
    tick=busy_to=0;fake_limits=21;partial_hit=false;steer=edge_step=0;
    servo_last_sent=servo_position=0;wheel_fault=0;tree=(struct tree_session){0};
    demo_config.count=0;
    for(unsigned i=0;i<4;i++)wheel_cps[i]=0;
    rc_control_init(&control,0);
    spray=(spray_bench_t){.stored={9000,1700,2000,false,100,0}};
    spray_command(&spray,&spray_io,&(rc_frame_t){RC_SPRAY,1,RC_SPRAY_ENTER,0},1500,0);
    const bool dual=mode>=24;
    bool fast=false,slow=false;
    const bool fixed=mode>=15 && mode<=18;
    const int depth=mode==17?114:mode==18?144:129;
    const uint16_t ms[3]={fixed||mode==6?0:1300,fixed||mode==6?0:700,1800};
    const uint16_t pwm[3]={270,310,230};
    for(unsigned j=0;j<3;j++){
        const rc_frame_t cfg={(uint8_t)(RC_DEMO_EXIT+j),(uint16_t)(j+2u),(int16_t)ms[j],(int16_t)pwm[j]};
        tree_demo_config(&cfg,0);
    }
    for(unsigned j=0;j<3;j++){
        probe[j]=(tree_range_t){0};
        tree_read(j,(int16_t)(j?54:depth),j?260:0,1,0);
    }
    const bool dry=mode==1;
    const rc_frame_t job={mode==23?RC_TREE_JOB:fixed||mode==22?RC_DEMO_JOB:RC_DEMO_PREPARE,5,3600,(int16_t)(2048|(dual?8192:0)|(dry?0:16384))};
    tree_begin(&job,0);
    if(mode==22 || mode==23){
        assert(!tree_active() && tree.error==T_PRECHECK && !control.armed && !spray.pump);
        return;
    }
    assert(tree_active() && tree.preparing==!fixed && tree.fixed_base==fixed && tree.demo && demo_config.count==0);
    uint16_t seq=5;unsigned back_at=0,back_stop=0,ready_at=0,exit_at=0,exit_stop=0;
    bool seen_back=false,seen_approach=false,wet=false,go=false,forward_trim=false,reverse_trim=false;
    int plant=(mode==8?210:mode==9?98:-225),residual=0;unsigned pulses=0;
    uint16_t prior_frame=0;

    for(tick=10;tick<65000u && tree_active();tick+=10){
        if(spray.position>0)fake_limits=0;
        if(spray.state==SPRAY_DONE && mode!=28)fake_limits=21;
        if(mode==30 && exit_at)fake_limits=0;
        if(!(tick%100u))for(unsigned j=0;j<3;j++)tree_read(j,(int16_t)(j?54:depth),j?260:0,(uint16_t)(tick/100u+1u),tick);
        if(!(tick%50u) && !(mode==3 && tree.phase==DEMO_READY)){
            const bool approaching=tree.phase==DEMO_APPROACH;
            const bool trim=tree.phase==DEMO_TRIM || tree.phase==DEMO_TRIM_WAIT;
            if(mode==20 && approaching && tick-tree.since>=850u)plant=100;
            const int16_t scene=(int16_t)((mode>=7 && (approaching || trim))?plant:0);
            int16_t x=scene;
            if(demo_front()){
                unsigned t=tick-tree.since;
                x=(int16_t)(mode==25?2998:mode==26?0:t<600?2060:t<900?2260:t<1200?2350:2998);
                if(mode==27 && t>=900)x=997;
                if(mode==31 && t<350)x=2998;
                if(mode==32 && t>=900)x=2998;
                if(mode==33 && t>=600)x=2110;
            }else if(dual && approaching && tick-tree.since<200u)x=2350;
            else if(fixed)x=mode==16?-51:50;
            else if((mode==19 && tree.phase==VERIFY && go) || (mode==11 && trim))x=997;
            else if((mode==2 || (mode==21 && (trim || tick-tree.since>=850u))) && (approaching||trim))x=998;
            else if(mode<7 && approaching && tick-tree.since<800u)x=-160;
            tree_receive(&(rc_frame_t){(tree.phase==VERIFY || tree.phase==DEMO_TRIM_WAIT)?RC_TREE_PARKED:mode==20&&approaching?RC_TREE_SLOW:RC_TREE_FRAME,++seq,x,(int16_t)(mode==29 && demo_front() && tick-tree.since>=1200?777:tick/250u+1u)},tick);
        }
        if(tree.phase==DEMO_READY){
            if(!ready_at)ready_at=tick;
            assert(!control.armed && !spray.pump && spray.position==0);
            if(mode!=3 && tick-ready_at>=(mode==0?30000u:700u) && !go){
                /* Old sequence cannot advance; a duplicated GO cannot restart. */
                tree_receive(&(rc_frame_t){RC_DEMO_GO,tree.seq,0,0},tick);
                assert(tree.phase==DEMO_READY);
                tree_receive(&(rc_frame_t){RC_DEMO_GO,++seq,0,0},tick);
                assert(tree.phase==(dual?DEMO_FRONT:DEMO_APPROACH));
                const uint32_t began=tree.since;
                tree_receive(&(rc_frame_t){RC_DEMO_GO,++seq,0,0},tick);
                assert(tree.since==began);go=true;
            }
        }
        if(mode==4 && tree.phase==DEMO_BACK && tree.moving)
            tree_receive(&(rc_frame_t){RC_STOP,0,0,0},tick);
        if(mode==5 && tree.phase==DEMO_APPROACH && tree.moving)control.estop=true;
        if(mode>=7 && mode!=10 && mode!=11 && tree.phase==DEMO_TRIM){
            residual+=(int)control.output[0]*10;
            plant+=residual/800;residual%=800;
        }
        if(mode==12 && tree.phase==DEMO_TRIM && tree.moving)control.estop=true;
        if(mode==13 && tree.phase==DEMO_TRIM && tree.moving)
            tree_receive(&(rc_frame_t){RC_STOP,0,0,0},tick);
        const enum tree_phase was=tree.phase;
        const uint16_t used_frame=tree.frame;
        const bool lost=mode==21 && was==DEMO_APPROACH && tree.offset==998;
        spray_guard(&spray,&spray_io,control.estop,tick);
        rc_control_tick(&control,tick);
        if(tree_active())tree_tick(tick);
        if(tick%50u==0)tree_edges(tick,50u,0);
        if(lost)assert(!control.armed && tree.phase==DEMO_TRIM_WAIT);
        if(fixed)assert(!control.armed && !control.output[0] && !control.output[1] && !tree.moving);
        if(was==DEMO_TRIM_WAIT && tree.phase==DEMO_TRIM){
            assert(!prior_frame || used_frame!=prior_frame);prior_frame=used_frame;++pulses;
        }
        if(mode==14 && was==DEMO_TRIM && tree.phase==DEMO_TRIM_WAIT && pulses==1)plant=75;
        if(tree.phase==DEMO_TRIM_WAIT)assert(!control.armed && !spray.pump);
        if(control.armed){
            assert(!spray.pump && servo_last_sent==spray.opened);
            if(demo_front()){
                assert(dual && tree.frames>=2 && tree.offset!=998);
                if(tree.phase==DEMO_FRONT){assert(control.target[0]==230);fast=true;}
                else {assert(control.target[0]==138);slow=true;}
            }else if(tree.phase==DEMO_BACK){
                seen_back=true;if(!back_at)back_at=tick;
                assert(control.target[0]==-310 && control.target[1]==-310);
            }else if(tree.phase==DEMO_APPROACH){
                seen_approach=true;assert(control.target[0]==(dual?138:mode==20?200:230) && control.target[0]==control.target[1]);
            }else if(tree.phase==DEMO_TRIM){
                assert(control.target[0]==control.target[1] && tree_abs(control.target[0])<=200);
                assert(tree.trim_ms<=280 && tree.trim_ms>=120);
                if(control.target[0]>0)forward_trim=true;else reverse_trim=true;
            }else{
                assert(tree.phase==DEPART && control.target[0]==270 && control.target[1]==270);
                assert(spray.state==SPRAY_DONE && bottom(fake_limits));
                if(!exit_at)exit_at=tick;
            }
        }
        if(back_at && !control.armed && !back_stop)back_stop=tick;
        if(exit_at && !control.armed && !exit_stop)exit_stop=tick;
        if(spray.pump){wet=true;assert(tree.phase==COATING && spray.state==SPRAY_ASCEND && !dry);}
    }
    assert(!control.armed && !control.output[0] && !control.output[1] && !spray.pump);
    if(dual){
        if(mode==24 || mode==31)assert((fast || mode==31) && slow && seen_approach && wet && exit_at && tree.phase==COMPLETE);
        else if(mode==30)assert(exit_at && tree.phase==ABORTED && tree.error==T_RETURN_LOW);
        else{
            assert(tree.phase==ABORTED && !exit_at);
            if(mode==28)assert(wet && tree.error==T_RETURN_LOW);
            else assert(!seen_approach && !wet);
        }
        printf("dual filming %u phase %d fault %d\n",mode,tree.phase,tree.error);
        return;
    }
    if(fixed){
        assert(!seen_back && !seen_approach && !exit_at && !go && !pulses);
        if(mode==15)assert(tree.phase==COMPLETE && wet && spray.position==0);
        else assert(tree.phase==ABORTED && !wet && tree.error==(mode==16?T_STATIONARY_OFFSET:T_DEPTH));
    }else if(mode==0 || mode==1 || mode==6 || mode==19 || mode==20 || ((mode>=7 && mode<=9) || mode==14)){
        assert(tree.phase==COMPLETE && spray.position==0 && spray.state==SPRAY_OFF && wet==!dry);
        assert(ready_at && go && (seen_approach || mode>=8));
        assert(spray.work_percent==100 && spray.stored.work_percent==100);
        if(mode>=7){
            assert(pulses && tree_abs(plant)<=50);
            if(mode==14)assert(forward_trim && reverse_trim);
            else if(mode==20)assert(seen_back && seen_approach && reverse_trim);
            else if(mode==19)assert(forward_trim);
            else if(mode==7)assert(forward_trim);
            else assert(reverse_trim);
        }
        if(mode!=6){assert(seen_back && back_stop-back_at==700 && exit_stop-exit_at==1300);}
        else assert(!seen_back && !exit_at);
    }else{
        assert(tree.phase==ABORTED);
        assert(tree.error==(mode==2 || mode==21?T_CAMERA:mode==3?T_LINK:mode==4 || mode==13?T_STOP:mode==10?T_CORRECTION:mode==11?T_FRAME_EXPIRED:T_SPRAY));
        assert(!wet);
    }
    if(mode==10)assert(pulses==3);
    if(mode==21)assert(seen_approach && tree.acquired && pulses==0 && !wet && tick-tree.since<3100u);
    printf("staged demo %u phase %d fault %d trims %u residual %d permille\n",
           mode,tree.phase,tree.error,pulses,fixed?(mode==16?-51:50):plant);
}
static void bad_demo_config(void){
    control=(rc_control_t){0};tree=(struct tree_session){0};spray.state=SPRAY_CALIBRATE;
    demo_config.count=0;
    tree_demo_config(&(rc_frame_t){RC_DEMO_BACK,2,1000,200},0);assert(!demo_config.count);
    tree_demo_config(&(rc_frame_t){RC_DEMO_EXIT,2,1000,601},0);assert(!demo_config.count);
    tree_demo_config(&(rc_frame_t){RC_DEMO_EXIT,2,1000,200},0);assert(demo_config.count==1);
    tree_demo_config(&(rc_frame_t){RC_DEMO_BACK,4,1000,200},0);assert(!demo_config.count);
    tree_demo_config(&(rc_frame_t){RC_DEMO_EXIT,2,1000,200},0);
    tree_demo_config(&(rc_frame_t){RC_DEMO_BACK,3,1000,200},1000);assert(!demo_config.count);
}

int main(void){
    assert(TREE_WORK_TOF_MIN_MM==117 && TREE_WORK_TOF_MAX_MM==141);
    normal_depth=117;run(DRY,9000);
    normal_depth=141;run(DRY,9000);
    normal_depth=128;
    setvbuf(stdout,NULL,_IONBF,0);for(int s=DRY;s<=GAP_WRONG_CAMERA;s++)run((enum scenario)s,9000);
    delayed_release=contact_on_return=true;
    run(WET,9000);
    early_return=true;run(DRY,9000);
    delayed_release=contact_on_return=early_return=false;
    homing_first=true;run(WET,8960);homing_first=false;
    run(WET,75000);
    custom_hz=4275;custom_pct=75;run(FRONT_OK,12000);
    custom_hz=3601;custom_pct=50;run(DRY,18000);
    custom_hz=7200;custom_pct=100;run(FRONT_DRY,10000);
    custom_hz=200;custom_pct=50;run(WET,9000);
    for(int i=0;i<3;i++){
        const rc_frame_t invalid={RC_TREE_JOB,5,i==0?199:i==1?7201:3600,i==2?200:2248};
        spray.state=SPRAY_CALIBRATE;spray.lease_at=tick;
        tree_begin(&invalid,tick);
        assert(!tree_active() && spray.result==RC_SPRAY_REJECTED);
    }
    custom_hz=custom_pct=0;
    for(demo_case=1;demo_case<=4;demo_case++)run(WET,9000);
    demo_case=0;
    for(unsigned k=0;k<34;k++)staged_demo(k);
    bad_demo_config();
    assert(RC_TREE_DRY==23 && RC_TREE_WET==24);
    const rc_frame_t start={RC_SPRAY,5,RC_TREE_DRY,200};
    spray.state=SPRAY_CALIBRATE;spray.lease_at=tick;
    fake_limits=0;tree_begin(&start,tick);
    assert(!tree_active() && tree.error==T_PRECHECK && spray.result==RC_SPRAY_REJECTED);
    fake_limits=21;spray.stored.opened=0;tree_begin(&start,tick);
    assert(!tree_active() && tree.error==T_PRECHECK && spray.result==RC_SPRAY_REJECTED);
    return 0;
}
