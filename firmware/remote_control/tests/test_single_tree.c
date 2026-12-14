#include <assert.h>
#include <stdio.h>
#include "rc_control.h"
#include "rc_spray_bench.h"
#define ROBOT_WHEEL_FULL_SCALE_CPS 1200
static rc_control_t control;
static spray_bench_t spray;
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
static spray_slide_t state(void){return tick<busy_to?SPRAY_SLIDE_RUNNING:SPRAY_SLIDE_IDLE;}
static bool send_servo(uint16_t p,uint32_t now){(void)now;servo_last_sent=servo_position=p;return true;}
static bool busy(void){return false;}
static void halt(void){busy_to=0;}
static uint16_t limits(void){return fake_limits;}
static uint16_t completed(void){return burst;}
static const spray_outputs_t spray_io={slide,state,send_servo,busy,halt,NULL,limits,completed};
#include "../stm32/App/single_tree.h"
enum scenario { DRY, WET, NO_TAIL, LOST_LINK, REPEAT_IMAGE, MISSING_DEPTH, WHEEL_FAULT,
                ESTOP, STOP, EARLY_HIT, STUCK_LOW, BAD_BUS, OVERSHOOT, LOST_LOW,
                REPEAT_RANGE, REPEAT_REAR, TAIL_DROPOUT, REVERSE, BAD_SERVO, BOTH_LIMITS, NO_TARGET, DUP_LINK, DROP_DURING_WET, DROP_DEPART, OVERSPEED,
                FRONT_OK, FAR, NEAR, EXCESS, NO_EDGE, NO_FRONT, BAD_HANDOFF,
                FROZEN_WORK, WRONG_TURN, BAD_DEPTH_UP, STALE_FRONT, EARLY_FRONT, NEAR_FINAL, UNSTABLE_RANGE, EMPTY_WORK, LOST_TRANSFER, FRONT_DRY, MAX_RIGHT, MAX_LEFT };
static void run(enum scenario s,int travel){
    const bool route=s>=FRONT_OK, dry=s==DRY || s==FRONT_DRY;
    bool turned=false,slowed=false,measured=false;
    int accum=0;
    steer=0;tick=0;fake_limits=21;edge_step=0;wheel_fault=0;busy_to=0;servo_position=0;
    tree=(struct tree_session){0};
    for(unsigned i=0;i<4;i++)wheel_cps[i]=0;
    rc_control_init(&control,0);
    spray=(spray_bench_t){.stored={travel,1700,2000,false,100}};
    rc_frame_t enter={RC_SPRAY,1,RC_SPRAY_ENTER,0};
    spray_command(&spray,&spray_io,&enter,1500,0);
    for(unsigned i=0;i<3;i++)tree_read(i,-1,7,1,0);
    rc_frame_t start={RC_SPRAY,2,dry?RC_TREE_DRY:RC_TREE_WET,dry?6344:200};
    if(route)start.right|=8192;
    tree_begin(&start,0);assert(tree_active());
    assert(tree.scale==200 && spray.hz==(dry?7200:3600));
    bool wet=false,overlap=false,park_before_low=false,moved=false;
    unsigned last=0;
    for(tick=10;tick<115000u && tree_active();tick+=10){
        unsigned d=tree_mm();
        if(s!=STUCK_LOW && spray.position>0)fake_limits=0;
        if(s!=LOST_LOW && spray.state==SPRAY_DONE)fake_limits=21;
        if(!(tick%100u)){
            uint16_t seq=(uint16_t)(1+tick/100u);
            if(s!=REPEAT_RANGE || tree.phase!=VERIFY)
                tree_read(0,s==MISSING_DEPTH || (s==BAD_DEPTH_UP && spray.pump)?141:
                       s==NEAR_FINAL && tree.phase==VERIFY?108:117,
                       route && tree.phase>=FRONT && d<175?7:0,seq,tick);
            bool seen=route && tree.phase>=FRONT && s!=NO_FRONT && s!=NO_EDGE &&
                      d>=(s==EARLY_FRONT?12u:100u) && d<146;
            tree_read(1,s==UNSTABLE_RANGE?(seq%2?201:189):s==MAX_RIGHT?204:s==MAX_LEFT?186:s==EXCESS?210:s==NEAR?189:(s==FAR || s==WRONG_TURN)?201:195,
                      s==BAD_BUS?256:seen?0:7,seq,tick);
            bool hit=tree.phase>=DEPART && tree.phase<=PARKING && d>=65 && d<154 && s!=NO_TAIL;
            if(s==EARLY_HIT && tree.phase==DEPART)hit=true;
            if(s==TAIL_DROPOUT && tree.hits)hit=false;
            if(s!=REPEAT_REAR || !tree.hits)tree_read(2,hit?195:-1,hit?0:7,seq,tick);
        }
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
            if(s==DUP_LINK && tick>1600)v.seq=34;
            if(s==NO_TARGET)v.left=999;
            if((s!=LOST_LINK || tick<1600) && (s!=DROP_DURING_WET || !spray.pump)
                && (s!=DROP_DEPART || tree.phase<DEPART))tree_receive(&v,tick);
            edge_step=control.output[0]?2:0;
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
        if(s==STOP && tree.phase==PASSING)tree_receive(&(rc_frame_t){RC_STOP,0,0,0},tick);
        spray_guard(&spray,&spray_io,control.estop,tick);
        rc_control_tick(&control,tick);
        if(tree_active())tree_tick(tick);
        if(spray.pump){wet=true;assert(spray.state==SPRAY_ASCEND && !control.armed && !dry);}
        if(control.output[0]){
            moved=true;assert(control.output[0]>0 && control.output[1]>0);
            if(control.output[1]!=control.output[0]){
                assert(tree.phase==TRANSFER);
                if(!turned)assert((control.output[0]>control.output[1])==(s!=NEAR && s!=MAX_LEFT));
                turned=true;
            }
            if(tree.phase==SEEK && control.target[0]==18)slowed=true;
            assert(tree.phase!=PASSING && tree.phase!=PARKING && tree.phase!=MEASURE);
            assert(servo_position==1700 && !spray.pump);
            if(spray.state==SPRAY_RETURN)overlap=true;
        }
        if(tree.phase==PARKING && spray.state==SPRAY_RETURN)park_before_low=true;
        if(tree.phase==COATING)assert(s!=MISSING_DEPTH && s!=OVERSHOOT && s!=REPEAT_RANGE);
        if(tree.phase==MEASURE)measured=true;
        last=tree_mm();
    }
    printf("case %d phase %d fault %d travel %u mm time %u ms\n",s,tree.phase,tree.error,last,(unsigned)tick);
    assert(!control.armed && !control.output[0] && !control.output[1] && !spray.pump);
    if(s==WET || dry || s==FRONT_OK || s==NEAR || s==FAR || s==MAX_LEFT || s==MAX_RIGHT){
        if(route)assert(measured && slowed && turned==(s==NEAR || s==FAR || s==MAX_LEFT || s==MAX_RIGHT));
        assert(tree.phase==COMPLETE && moved && wet==!dry && overlap && last>=65 && last<70);
        assert(park_before_low==(travel>30000));
        assert(spray.position==0 && spray.state==SPRAY_OFF);
    } else {
        assert(tree.phase==ABORTED && tree.error!=T_OK);
        if(s==EXCESS || s==WRONG_TURN)assert(tree.error==T_CORRECTION);
        if(s==UNSTABLE_RANGE)assert(tree.error==T_RANGE);
        if(s==BAD_HANDOFF || s==FROZEN_WORK || s==STALE_FRONT || s==LOST_TRANSFER || s==EMPTY_WORK)
            assert(tree.error==T_CAMERA);
        if(s==BAD_DEPTH_UP)assert(wet && tree.error==T_DEPTH);
        if(s==TAIL_DROPOUT)assert(tree.error==T_TAIL);
    }
}
int main(void){
    setvbuf(stdout,NULL,_IONBF,0);for(int s=DRY;s<=MAX_LEFT;s++)run((enum scenario)s,9000);
    run(WET,75000);
    assert(RC_TREE_DRY==23 && RC_TREE_WET==24);
    const rc_frame_t start={RC_SPRAY,5,RC_TREE_DRY,200};
    spray.state=SPRAY_CALIBRATE;spray.lease_at=tick;
    fake_limits=0;tree_begin(&start,tick);
    assert(!tree_active() && tree.error==T_PRECHECK && spray.result==RC_SPRAY_REJECTED);
    fake_limits=21;spray.stored.opened=0;tree_begin(&start,tick);
    assert(!tree_active() && tree.error==T_PRECHECK && spray.result==RC_SPRAY_REJECTED);
    return 0;
}
