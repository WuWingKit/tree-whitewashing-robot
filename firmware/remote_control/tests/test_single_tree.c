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
static int32_t delta;
static int32_t wheel_last_edges(unsigned i){(void)i;return delta;}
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
                REPEAT_RANGE, REPEAT_REAR, TAIL_DROPOUT, REVERSE, BAD_SERVO, BOTH_LIMITS, NO_TARGET, DUP_LINK, DROP_DURING_WET, DROP_DEPART, OVERSPEED };
static void run(enum scenario s,int travel){
    tick=0;fake_limits=21;delta=0;wheel_fault=0;busy_to=0;servo_position=0;
    tree=(struct tree_session){0};
    for(unsigned i=0;i<4;i++)wheel_cps[i]=0;
    rc_control_init(&control,0);
    spray=(spray_bench_t){.stored={travel,1700,2000,false,100}};
    rc_frame_t enter={RC_SPRAY,1,RC_SPRAY_ENTER,0};
    spray_command(&spray,&spray_io,&enter,1500,0);
    for(unsigned i=0;i<3;i++)tree_read(i,-1,7,1,0);
    rc_frame_t start={RC_SPRAY,2,s==DRY?RC_TREE_DRY:RC_TREE_WET,s==DRY?6344:200};
    tree_begin(&start,0);assert(tree_active());
    assert(tree.scale==200 && spray.hz==(s==DRY?7200:3600));
    bool wet=false,overlap=false,park_before_low=false,moved=false;
    unsigned last=0;
    for(tick=10;tick<60000u && tree_active();tick+=10){
        unsigned d=tree_mm();
        if(s!=STUCK_LOW && spray.position>0)fake_limits=0;
        if(s!=LOST_LOW && spray.state==SPRAY_DONE)fake_limits=21;
        if(!(tick%100u)){
            uint16_t seq=(uint16_t)(1+tick/100u);
            if(s!=REPEAT_RANGE || tree.phase!=VERIFY)
                tree_read(0,s==MISSING_DEPTH?141:117,0,seq,tick);
            tree_read(1,-1,s==BAD_BUS?256:7,seq,tick);
            bool hit=tree.phase>=DEPART && d>=65 && d<154 && s!=NO_TAIL;
            if(s==EARLY_HIT && tree.phase==DEPART)hit=true;
            if(s==TAIL_DROPOUT && d>=75)hit=false;
            if(s!=REPEAT_REAR || !tree.hits)tree_read(2,hit?195:-1,hit?0:7,seq,tick);
        }
        if(!(tick%50u)){
            const int16_t error=s==OVERSHOOT?100:(d<9?-160:0);
            rc_frame_t v={RC_TREE_FRAME,(uint16_t)(tick/50u+2u),error,(int16_t)(s==REPEAT_IMAGE?1:tick/250u)};
            if(s==DUP_LINK && tick>1600)v.seq=34;
            if(s==NO_TARGET)v.left=999;
            if((s!=LOST_LINK || tick<1600) && (s!=DROP_DURING_WET || !spray.pump)
                && (s!=DROP_DEPART || tree.phase<DEPART))tree_receive(&v,tick);
            delta=control.output[0]?2:0;
            if(s==REVERSE)delta=-delta;
            if(s==OVERSPEED && delta)delta=12;
            for(unsigned j=0;j<4;j++)wheel_cps[j]=(int16_t)(delta*20);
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
        if(spray.pump){wet=true;assert(spray.state==SPRAY_ASCEND && !control.armed && s!=DRY);}
        if(control.output[0]){
            moved=true;assert(control.output[0]>0 && control.output[1]==control.output[0]);
            assert(servo_position==1700 && !spray.pump);
            if(spray.state==SPRAY_RETURN)overlap=true;
        }
        if(tree.phase==PARKING && spray.state==SPRAY_RETURN)park_before_low=true;
        if(tree.phase==COATING)assert(s!=MISSING_DEPTH && s!=OVERSHOOT && s!=REPEAT_RANGE);
        last=tree_mm();
    }
    printf("case %d phase %d fault %d travel %u mm time %u ms\n",s,tree.phase,tree.error,last,(unsigned)tick);
    assert(!control.armed && !control.output[0] && !control.output[1] && !spray.pump);
    if(s==WET || s==DRY){
        assert(tree.phase==COMPLETE && moved && wet==(s==WET) && overlap && last>=154 && last<180);
        assert(park_before_low==(travel>30000));
        assert(spray.position==0 && spray.state==SPRAY_OFF);
    } else assert(tree.phase==ABORTED && tree.error!=T_OK);
}
int main(void){
    setvbuf(stdout,NULL,_IONBF,0);for(int s=DRY;s<=OVERSPEED;s++)run((enum scenario)s,9000);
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
