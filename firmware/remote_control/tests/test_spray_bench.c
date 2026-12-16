#include <assert.h>
#include <stdio.h>
#include "rc_spray_bench.h"

static spray_bench_t bench;
static uint32_t now;
static uint16_t seq;
static int32_t physical;
static uint16_t target;
static bool pending_slide, refuse_slide, refuse_servo, refuse_save;
static unsigned saves;
static spray_profile_t persisted;
static unsigned stops, motor_events, servo_events;
static uint32_t remaining_ms;
static int16_t active_delta;

static bool slide_start(bool direction_a,uint16_t pulses,uint16_t hz) {
    assert(!pending_slide && pulses>0 && pulses<=RC_SPRAY_JOG_MAX && hz>=200 && hz<=RC_SPRAY_MAX_HZ);
    if(refuse_slide) return false;
    pending_slide=true;
    remaining_ms=((uint32_t)pulses*1000u+hz-1u)/hz;
    active_delta=direction_a?(int16_t)pulses:-(int16_t)pulses;
    ++motor_events;
    return true;
}
static spray_slide_t slide_status(void) {
    return pending_slide?SPRAY_SLIDE_RUNNING:SPRAY_SLIDE_IDLE;
}
static bool servo_send(uint16_t position,uint32_t at) {
    assert(at==now && !pending_slide && !bench.pump);
    if(refuse_servo) return false;
    target=position;
    ++servo_events;
    return true;
}
static bool servo_idle(void) {return false;}
static void shutdown(void) {pending_slide=false;++stops;}
static bool save(const spray_profile_t *profile) {
    if(refuse_save) return false;
    persisted=*profile;
    ++saves;
    return true;
}
static const spray_outputs_t outputs={slide_start,slide_status,servo_send,servo_idle,shutdown,save,NULL,NULL};

static uint16_t command(int16_t op,int16_t arg) {
    rc_frame_t frame={RC_SPRAY,++seq,op,arg};
    spray_command(&bench,&outputs,&frame,1500,now);
    return frame.seq;
}
static void advance(uint32_t milliseconds,bool heartbeat) {
    while(milliseconds--) {
        ++now;
        if(pending_slide && --remaining_ms==0) {
            pending_slide=false;
            physical+=active_delta;
        }
        if(heartbeat && now%50u==0u) (void)command(RC_SPRAY_HEARTBEAT,0);
        spray_tick(&bench,&outputs,false,now);
        if(bench.pump) {
            assert(bench.state==SPRAY_ASCEND && pending_slide && active_delta>0);
            assert(target==bench.closed);
        }
    }
}
static void setup(void) {
    bench=(spray_bench_t){.state=SPRAY_OFF};
    now=0;seq=65520;physical=0;target=0;
    pending_slide=refuse_slide=refuse_servo=refuse_save=false;
    saves=0;
    stops=motor_events=servo_events=0;
}
static void calibrate(uint16_t servo_open) {
    assert(bench.state==SPRAY_CALIBRATE);
    command(RC_SPRAY_JOG_RATE,200);
    assert(bench.result==RC_SPRAY_OK);
    command(RC_SPRAY_AUTO_WET,200);
    assert(bench.result==RC_SPRAY_REJECTED && !motor_events && !servo_events);
    command(RC_SPRAY_MARK_HIGH,0);
    assert(bench.result==RC_SPRAY_REJECTED);
    command(RC_SPRAY_JOG,-12);advance(70,true);
    assert(physical==-12 && bench.position==-12);
    command(RC_SPRAY_MARK_LOW,0);
    command(RC_SPRAY_JOG,-1);
    assert(bench.result==RC_SPRAY_REJECTED);
    command(RC_SPRAY_JOG,128);advance(650,true);
    command(RC_SPRAY_JOG,27);advance(145,true);
    command(RC_SPRAY_MARK_HIGH,0);
    assert(bench.high==155 && bench.position==155);
    command(RC_SPRAY_JOG,1);
    assert(bench.result==RC_SPRAY_REJECTED);
    command(RC_SPRAY_MARK_OPEN,0);
    assert(bench.result==RC_SPRAY_REJECTED);
    command(RC_SPRAY_SERVO_TRIM,(int16_t)(servo_open-1500));
    command(RC_SPRAY_MARK_OPEN,0);
    assert(bench.result==RC_SPRAY_REJECTED);
    advance(660,true);
    command(RC_SPRAY_MARK_OPEN,0);
    assert(bench.opened==servo_open);
    command(RC_SPRAY_SERVO_TRIM,-20);advance(660,true);
    command(RC_SPRAY_MARK_CLOSE,0);
    assert(bench.closed==servo_open-20 && spray_ready(&bench) && saves==1 && persisted.travel==155);
}
int main(void) {
    setup();
    command(RC_SPRAY_ENTER,0);
    calibrate(1520);
    command(RC_SPRAY_AUTO_WET,200);advance(1,true);
    assert(bench.state==SPRAY_OPEN_FIRST && target==1520 && !bench.pump);
    advance(660,true);
    assert(bench.state==SPRAY_GO_LOW && !bench.pump && active_delta==-128);
    advance(790,true);
    assert(bench.state==SPRAY_CLOSE && target==1500 && physical==-12 && !bench.pump);
    advance(650,true);
    assert(bench.state==SPRAY_ASCEND && bench.pump && active_delta==128);
    advance(790,true);
    assert(bench.state==SPRAY_OPEN_TOP && !bench.pump && target==1520 && physical==143);
    advance(1460,true);
    assert(bench.state==SPRAY_DONE && !bench.pump && !pending_slide);
    assert(bench.position==0 && physical==-12 && stops==0);
    command(RC_SPRAY_START_DRY,200);
    assert(bench.result==RC_SPRAY_REJECTED && bench.state==SPRAY_DONE);
    command(RC_SPRAY_AUTO_DRY,7201);assert(bench.result==RC_SPRAY_REJECTED);
    command(RC_SPRAY_AUTO_DRY,7200);assert(bench.result==RC_SPRAY_OK && bench.hz==7200);
    for(unsigned i=0;i<4300;++i) {advance(1,false);assert(!bench.pump);}
    assert(bench.state==SPRAY_DONE && physical==-12);

    command(RC_SPRAY_ENTER,0);
    command(RC_SPRAY_AUTO_WET,200);advance(1500,true);
    assert(bench.pump);
    advance(400,false);
    assert(bench.state==SPRAY_ASCEND && bench.pump);
    advance(3000,false);
    assert(bench.state==SPRAY_DONE && !bench.pump && !pending_slide && spray_ready(&bench) && stops==0);
    command(RC_SPRAY_ENTER,0);
    assert(bench.state==SPRAY_CALIBRATE && spray_ready(&bench));
    command(RC_SPRAY_EXIT,0);
    assert(bench.state==SPRAY_OFF);
    command(RC_SPRAY_ENTER,0);
    assert(bench.state==SPRAY_CALIBRATE && !spray_ready(&bench) && spray_saved(&bench));

    setup();command(RC_SPRAY_ENTER,0);calibrate(1520);
    command(RC_SPRAY_AUTO_WET,200);advance(2120,true);
    assert(bench.pump && pending_slide);
    spray_tick(&bench,&outputs,true,now);
    assert(bench.state==SPRAY_FAULT && !bench.pump && !pending_slide && stops==1);
    assert(spray_saved(&bench) && !spray_ready(&bench));
    command(RC_SPRAY_ENTER,0);
    assert(bench.high==155 && bench.opened==1520 && bench.closed==1500 && !bench.low_set);
    command(RC_SPRAY_MARK_LOW,0);
    assert(spray_ready(&bench) && saves==1);

    setup();command(RC_SPRAY_ENTER,0);
    command(RC_SPRAY_MARK_LOW,0);refuse_slide=true;
    command(RC_SPRAY_JOG,8);
    assert(bench.state==SPRAY_FAULT && !bench.low_set && stops==1);

    setup();command(RC_SPRAY_ENTER,0);calibrate(1520);refuse_servo=true;
    command(RC_SPRAY_AUTO_WET,200);advance(1,true);
    assert(bench.state==SPRAY_FAULT && !bench.pump && stops==1);
    assert(bench.reason==SPRAY_STOP_SERVO);

    setup();command(RC_SPRAY_ENTER,0);
    assert(bench.jog_hz==800);
    command(RC_SPRAY_MARK_LOW,0);
    command(RC_SPRAY_JOG_RATE,400);
    command(RC_SPRAY_JOG,256);advance(1000,false);
    assert(bench.state==SPRAY_CALIBRATE && bench.low_set && bench.position==256);
    assert(!bench.pump && !pending_slide && stops==0);
    command(RC_SPRAY_MARK_HIGH,0);
    assert(bench.result==RC_SPRAY_REJECTED && !bench.high);
    command(RC_SPRAY_ENTER,0);
    assert(bench.low_set && bench.position==256 && bench.jog_hz==400);
    command(RC_SPRAY_MARK_HIGH,0);
    assert(bench.result==RC_SPRAY_OK && bench.high==256);
    command(RC_SPRAY_JOG,32);
    assert(bench.result==RC_SPRAY_REJECTED && bench.position==256);
    command(RC_SPRAY_JOG_RATE,2400);
    command(RC_SPRAY_ENTER,0);
    command(RC_SPRAY_JOG,-128);advance(70,true);
    assert(bench.position==128 && physical==128);

    setup();command(RC_SPRAY_ENTER,0);calibrate(1520);
    command(RC_SPRAY_AUTO_WET,1200);advance(1750,true);
    assert(bench.state==SPRAY_ASCEND && bench.pump && bench.run_hz>=400);
    advance(400,false);
    assert(bench.state==SPRAY_OPEN_TOP && !bench.pump);
    spray_stop(&bench,&outputs,SPRAY_STOP_OPERATOR);
    assert(bench.state==SPRAY_FAULT && bench.reason==SPRAY_STOP_OPERATOR && spray_saved(&bench));

    setup();bench.stored=persisted;command(RC_SPRAY_ENTER,0);
    assert(bench.high==155 && bench.opened==1520 && bench.closed==1500 && !spray_ready(&bench));
    command(RC_SPRAY_MARK_LOW,0);assert(spray_ready(&bench) && saves==0);

    setup();command(RC_SPRAY_ENTER,0);
    command(RC_SPRAY_HOLD_SLIDE,256);
    command(RC_SPRAY_HEARTBEAT,1);advance(125,false);
    assert(motor_events>=2 && bench.position>0);
    command(RC_SPRAY_HEARTBEAT,0);advance(500,false);
    assert(!bench.hold_mode && !pending_slide);
    const unsigned stopped=motor_events;
    advance(130,false);assert(motor_events==stopped);
    command(RC_SPRAY_ENTER,0);
    command(RC_SPRAY_HOLD_SERVO,20);advance(350,false);
    assert(servo_events==2 && target==1540);
    advance(950,false);
    assert(servo_events==3 && !bench.hold_mode && !bench.servo_pending);

    setup();command(RC_SPRAY_ENTER,0);
    command(RC_SPRAY_MARK_LOW,0);
    command(RC_SPRAY_JOG,40);advance(60,true);
    command(RC_SPRAY_MARK_HIGH,0);
    command(RC_SPRAY_SERVO_TRIM,-20);advance(660,true);
    command(RC_SPRAY_MARK_OPEN,0);
    command(RC_SPRAY_SERVO_TRIM,20);advance(660,true);
    refuse_save=true;
    command(RC_SPRAY_MARK_CLOSE,0);
    assert(bench.result==RC_SPRAY_REJECTED && bench.reason==SPRAY_STOP_SAVE && !spray_ready(&bench));
    command(RC_SPRAY_AUTO_WET,200);
    assert(bench.state==SPRAY_CALIBRATE && !bench.pump);
    refuse_save=false;
    command(RC_SPRAY_SAVE,0);
    assert(spray_ready(&bench) && bench.reason==0 && saves==1);

    puts("Spray bench: calibrated travel, wet/dry order, lease and E-stop, timer and servo failure passed.");
    return 0;
}
