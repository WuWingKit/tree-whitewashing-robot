#include <assert.h>
#include <stdio.h>
#include "rc_spray_bench.h"
#include "rc_slide_limits.h"
#include "rc_slide_pulses.h"
#include "rc_spray_record.h"

static spray_bench_t b;
static rc_slide_limits_t switches;
static rc_slide_pulses_t pulses;
static uint32_t now;
static uint16_t seq,hz;
static int32_t physical,span;
static unsigned saves,servos,stops;
static spray_profile_t written;
static bool jam_low,jam_high,refuse_save;
static uint16_t limits(void) {return rc_slide_limits_flags(&switches);}
static uint16_t completed(void) {return (uint16_t)pulses.emitted;}
static void sample(void) {
    const uint8_t raw=(physical<=0 && !jam_low?1u:0u)|(physical>=span && !jam_high?2u:0u);
    rc_slide_limits_sample(&switches,raw,now);
    if(pulses.active && rc_slide_limits_blocked(limits(),!pulses.direction_a))
        rc_slide_pulses_halt(&pulses,false,false,true);
}
static bool start(bool a,uint16_t count,uint16_t rate) {
    assert(!pulses.active && count>0 && count<=256);
    if(rc_slide_limits_blocked(limits(),!a)) return false;
    hz=rate;rc_slide_pulses_begin(&pulses,a,count);return true;
}
static spray_slide_t progress(void) {
    return pulses.active?SPRAY_SLIDE_RUNNING:pulses.limited?SPRAY_SLIDE_LIMIT:SPRAY_SLIDE_IDLE;
}
static bool servo(uint16_t target,uint32_t at) {(void)target;(void)at;++servos;return true;}
static bool busy(void) {return false;}
static void shutdown(void) {pulses.active=false;++stops;}
static bool save(const spray_profile_t *p) {if(refuse_save) return false;written=*p;++saves;return true;}
static const spray_outputs_t io={start,progress,servo,busy,shutdown,save,limits,completed};
static void command(int16_t op,int16_t arg) {
    const rc_frame_t c={RC_SPRAY,++seq,op,arg};spray_command(&b,&io,&c,1500,now);
}
static void setup(void) {
    b=(spray_bench_t){.state=SPRAY_OFF,.stored={1000,1600,1200,true,0,0}};
    switches=(rc_slide_limits_t){0};pulses=(rc_slide_pulses_t){0};
    now=100;seq=0;physical=350;span=1000;saves=servos=stops=0;
    jam_low=jam_high=refuse_save=false;sample();command(RC_SPRAY_ENTER,0);
    assert(!b.up_a && b.high==1000 && b.opened==1600 && b.closed==1200);
}
static void tick(bool heartbeat) {
    ++now;
    if(heartbeat && now%50u==0) command(RC_SPRAY_HEARTBEAT,0);
    if(pulses.active) {
        for(unsigned n=0;n<4 && pulses.active;++n) { /* simulate up to 4 periods/ms */
            physical+=pulses.direction_a?-1:1;
            (void)rc_slide_pulses_period(&pulses);sample();
        }
    }
    sample();spray_tick(&b,&io,false,now);
    assert(!b.pump);
}
static void finish_homing(void) {
    for(unsigned n=0;n<5000 && spray_homing(&b);++n) tick(true);
    assert(!spray_homing(&b));
}
int main(void) {
    rc_slide_limits_t s={0};
    rc_slide_limits_sample(&s,0,0);
    rc_slide_limits_sample(&s,1,1);
    assert(rc_slide_limits_blocked(rc_slide_limits_flags(&s),false));
    assert(!rc_slide_limits_blocked(rc_slide_limits_flags(&s),true));
    assert(!(rc_slide_limits_flags(&s)&RC_LIMIT_LOW_STABLE));
    rc_slide_limits_sample(&s,0,5);rc_slide_limits_sample(&s,1,10);
    rc_slide_limits_sample(&s,1,30);assert(rc_slide_limits_flags(&s)&RC_LIMIT_LOW_STABLE);
    rc_slide_limits_sample(&s,0,31);rc_slide_limits_sample(&s,0,50);assert(s.blocked==1);
    rc_slide_limits_sample(&s,0,51);assert(s.blocked==0 && s.stable==0);
    rc_slide_limits_sample(&s,2,52);assert(!rc_slide_limits_blocked(rc_slide_limits_flags(&s),false));
    assert(rc_slide_limits_blocked(rc_slide_limits_flags(&s),true));
    s=(rc_slide_limits_t){0};rc_slide_limits_sample(&s,1,0xfffffff0u);rc_slide_limits_sample(&s,1,5);
    assert(s.stable==1); /* tick wrap */

    rc_slide_pulses_t p;rc_slide_pulses_begin(&p,false,128);
    for(unsigned n=0;n<37;++n) assert(!rc_slide_pulses_period(&p));
    rc_slide_pulses_halt(&p,false,true,true);assert(p.emitted==38 && p.limited && !p.active);
    rc_slide_pulses_halt(&p,true,true,true);assert(p.emitted==38); /* no double accounting */
    rc_slide_pulses_begin(&p,true,128);rc_slide_pulses_halt(&p,true,false,true);assert(p.emitted==1);
    rc_slide_pulses_begin(&p,true,2);assert(!rc_slide_pulses_period(&p));assert(rc_slide_pulses_period(&p));
    assert(p.emitted==2 && !p.active && !p.limited);

    spray_record_t record={SPRAY_FLASH_FORMAT_V1,9,12345,(1200u<<16)|1600u,1,0,0};
    spray_profile_t profile;
    assert(sizeof(record)==28 && spray_record_decode(&record,&profile));
    assert(profile.work_percent==100 && profile.opened==1600 && profile.closed==1200 && profile.travel==12345);
    for(unsigned ratio=50;ratio<=100;ratio+=25) {
        profile.work_percent=(uint8_t)ratio;record.format=SPRAY_FLASH_FORMAT;
        record.direction=spray_record_settings(&profile);assert(spray_record_decode(&record,&profile));
        assert(profile.work_percent==ratio && profile.travel==12345);
    }
    record.format=SPRAY_FLASH_FORMAT_V2;
    assert(spray_record_decode(&record,&profile) && !profile.release_pulses);
    record.direction|=1u<<16;assert(!spray_record_decode(&record,&profile));
    record.format=SPRAY_FLASH_FORMAT;profile.release_pulses=896;
    record.direction=spray_record_settings(&profile);
    assert(spray_record_decode(&record,&profile) && profile.release_pulses==896);
    record.direction=7201u<<16|75u<<8;assert(!spray_record_decode(&record,&profile));
    record.direction=75u<<8;
    record.direction|=4;assert(!spray_record_decode(&record,&profile));
    record.direction=60u<<8;assert(!spray_record_decode(&record,&profile));
    record.commit=0xffffffffu;assert(!spray_record_decode(&record,&profile));
    record=(spray_record_t){SPRAY_FLASH_FORMAT,10,12345,0,75u<<8,0,0};
    assert(spray_record_decode(&record,&profile) && profile.work_percent==75 && !profile.opened && !profile.closed);
    record.format=SPRAY_FLASH_FORMAT_V1;record.direction=0;
    assert(!spray_record_decode(&record,&profile)); /* the legacy format always contained a claw pair */

    setup();command(RC_SPRAY_AUTO_LIMITS,0);assert(b.state==SPRAY_SEEK_LOW);
    finish_homing();assert(b.state==SPRAY_CALIBRATE && b.high==span && b.position==0 && physical==0);
    assert(b.low_set && spray_ready(&b) && written.travel==span && saves==1 && hz==3600 && servos==0);
    assert(b.release_pulses>0 && b.release_pulses<=256 && limits()==21);
    const uint16_t release=b.release_pulses;
    assert(written.release_pulses==release);
    command(RC_SPRAY_EXIT,0);
    b=(spray_bench_t){.stored=written}; /* power cycle: RAM is gone */
    command(RC_SPRAY_ENTER,0);
    assert(b.release_pulses==release && limits()==21 && !b.low_set);
    command(RC_SPRAY_MARK_LOW,0);
    assert(spray_ready(&b));
    assert(written.opened==1600 && written.closed==1200 && !written.up_a);
    command(RC_SPRAY_WORK_PERCENT,50);assert(spray_work_end(&b)==500 && b.high==1000 && written.travel==1000);
    command(RC_SPRAY_WORK_PERCENT,75);assert(spray_work_end(&b)==750 && written.work_percent==75);
    command(RC_SPRAY_WORK_PERCENT,100);assert(spray_work_end(&b)==1000);
    command(RC_SPRAY_WORK_PERCENT,60);assert(b.result==RC_SPRAY_REJECTED && spray_work_end(&b)==1000);
    refuse_save=true;command(RC_SPRAY_WORK_PERCENT,75);
    assert(b.result==RC_SPRAY_REJECTED && b.reason==SPRAY_STOP_SAVE && spray_work_end(&b)==1000);
    refuse_save=false;
    command(RC_SPRAY_WORK_PERCENT,50);command(RC_SPRAY_AUTO_DRY,1200);
    int32_t peak=0;
    for(unsigned n=0;n<8000 && b.state!=SPRAY_DONE;++n) {tick(true);if(physical>peak) peak=physical;}
    assert(b.state==SPRAY_DONE && physical==0 && peak==500 && b.high==1000 && servos==3);
    command(RC_SPRAY_ENTER,0); /* reclaim the manual lease after the autonomous cycle */
    command(RC_SPRAY_RESET_SLIDE,0);assert(!b.high && b.opened==1600 && b.closed==1200 && b.stored.travel==1000);
    command(RC_SPRAY_JOG,-40);assert(b.result==RC_SPRAY_REJECTED && !pulses.active);
    command(RC_SPRAY_JOG,40);assert(pulses.active && !pulses.direction_a);
    for(unsigned n=0;n<30;++n) tick(true);
    assert(physical==40 && b.position==40); /* escape lower stop */

    setup();command(RC_SPRAY_RESET_SLIDE,0);physical=3;sample();command(RC_SPRAY_JOG,-128);
    for(unsigned n=0;n<40;++n) tick(true);
    assert(physical==0 && b.position==-3 && b.state==SPRAY_CALIBRATE && !pulses.active);
    command(RC_SPRAY_JOG,8);for(unsigned n=0;n<25;++n) tick(true);assert(physical==8);

    setup();physical=0;sample();for(unsigned n=0;n<25;++n) tick(true);
    command(RC_SPRAY_MARK_LOW,0);assert(b.low_set && b.high==1000 && spray_ready(&b));
    assert(written.opened==1600 && written.closed==1200);
    setup();command(RC_SPRAY_MARK_LOW,0);assert(!b.low_set && b.result==RC_SPRAY_REJECTED);
    command(RC_SPRAY_RESET_CAL,0);assert(b.opened==1600 && b.closed==1200);

    setup();command(RC_SPRAY_AUTO_LIMITS,0);for(unsigned n=0;n<450;++n) tick(false);
    assert(b.state==SPRAY_FAULT && b.reason==SPRAY_STOP_LINK && !saves && b.stored.travel==1000);
    setup();command(RC_SPRAY_AUTO_LIMITS,0);b.seek_end=now;tick(true);
    assert(b.state==SPRAY_FAULT && b.reason==SPRAY_STOP_LIMIT_TIMEOUT && !saves);
    setup();jam_low=true;command(RC_SPRAY_AUTO_LIMITS,0);b.seek_pulses=RC_SPRAY_MAX_POSITION;tick(true);
    assert(b.state==SPRAY_FAULT && b.reason==SPRAY_STOP_LIMIT_TIMEOUT && !saves);
    setup();command(RC_SPRAY_AUTO_LIMITS,0);refuse_save=true;finish_homing();
    assert(b.reason==SPRAY_STOP_SAVE && !spray_ready(&b) && b.stored.up_a && !saves);
    refuse_save=false;command(RC_SPRAY_SAVE,0);assert(spray_ready(&b) && saves==1);
    setup();command(RC_SPRAY_AUTO_LIMITS,0);spray_tick(&b,&io,true,now);
    assert(b.state==SPRAY_FAULT && b.reason==SPRAY_STOP_ESTOP && !saves && !servos);
    setup();physical=0;span=10;sample();command(RC_SPRAY_AUTO_LIMITS,0);finish_homing();
    assert(b.state==SPRAY_FAULT && b.reason==SPRAY_STOP_POSITION && !saves && b.stored.travel==1000);
    /* A stuck lower switch must not let release motion run without bound. */
    setup();physical=0;sample();command(RC_SPRAY_AUTO_LIMITS,0);
    b.state=SPRAY_RELEASE_LOW;b.seek_pulses=7200;tick(true);
    assert(b.state==SPRAY_FAULT && b.reason==SPRAY_STOP_LIMIT_TIMEOUT && !saves);
    setup();command(RC_SPRAY_AUTO_LIMITS,0);command(RC_SPRAY_EXIT,0);
    assert(b.state==SPRAY_OFF && !pulses.active && !saves);
    setup();rc_slide_limits_sample(&switches,3,now);command(RC_SPRAY_AUTO_LIMITS,0);
    assert(b.result==RC_SPRAY_REJECTED && !spray_homing(&b));

    setup();
    b=(spray_bench_t){.state=SPRAY_OFF};command(RC_SPRAY_ENTER,0);
    command(RC_SPRAY_WORK_PERCENT,75);
    assert(b.result==RC_SPRAY_REJECTED && !saves);
    command(RC_SPRAY_AUTO_LIMITS,0);finish_homing();
    assert(physical==0 && b.low_set && b.position==0 && b.high==span && saves==1 && !servos);
    assert(spray_slide_saved(&b) && !spray_saved(&b) && !spray_ready(&b));
    command(RC_SPRAY_WORK_PERCENT,75);
    assert(b.result==RC_SPRAY_OK && saves==2 && written.travel==span && written.work_percent==75);
    b=(spray_bench_t){.state=SPRAY_OFF,.stored=written};command(RC_SPRAY_ENTER,0);
    assert(b.high==span && spray_work_end(&b)==750 && !b.low_set && !spray_ready(&b));
    command(RC_SPRAY_AUTO_DRY,1200);
    assert(b.result==RC_SPRAY_REJECTED && b.state==SPRAY_CALIBRATE && !servos);
    /* The contact can close exactly on the last timer period. In that
     * case the pulse driver reports IDLE, not a truncated LIMIT burst. */
    for(unsigned mode=0;mode<4;mode++) {
        setup();
        const bool down=mode==1;
        physical=down?64:span-64;
        b.state=down?SPRAY_RETURN:SPRAY_ASCEND;
        b.slide_at=b.cycle_end=now+1000;
        b.position=down?80:(mode==2?650:920);
        b.work_percent=mode==3?75:100;
        if(mode==3)b.position=670;
        b.slide_delta=down?-64:64;
        assert(start(down,64,3600));
        for(unsigned n=0;n<16;n++)tick(false);
        assert(!pulses.active && !pulses.limited && !b.pump);
        if(mode==0)assert(b.state==SPRAY_OPEN_TOP && b.position==span);
        if(mode==1)assert(b.state==SPRAY_DONE && b.position==0);
        if(mode>=2)assert(b.state==SPRAY_FAULT && b.reason==SPRAY_STOP_LIMIT);
    }
    puts("Slide limits: NC debounce, homing, ratio settings, partial pulse accounting, slide-only save, reload and claw preservation passed.");
    return 0;
}
