#include "rc_sensor_guard.h"
#include "rc_control.h"
#include <assert.h>
#include <stdio.h>
static void configure(rc_guard_t *g) {
    const int values[]={0,30,50,25,25,250,5};unsigned i;
    rc_guard_init(g);assert(!rc_guard_enable(g,1));
    assert(!rc_guard_config(g,RC_GCFG_COMMIT,1));
    for(i=1;i<=6;i++) assert(rc_guard_config(g,i,values[i]));
    assert(rc_guard_config(g,RC_GCFG_COMMIT,1));assert(rc_guard_enable(g,1));
}
static void sample(rc_guard_t *g,uint32_t now) {
    unsigned i,j;
    for(j=0;j<3;j++) for(i=0;i<3;i++) rc_guard_update(g,i,i?70:40,0,now+j*10u);
}
int main(void) {
    rc_guard_t g;rc_control_t c;rc_frame_t f={RC_ARM,1,0,0};unsigned i;
    configure(&g);assert(rc_guard_check(&g,0,0)==RC_GUARD_STALE0);
    sample(&g,0);assert(!rc_guard_check(&g,20,1));
    assert((rc_guard_flags(&g,20)&15u)==15u);
    assert(!rc_guard_config(&g,RC_GCFG_RESET,0));
    rc_guard_update(&g,1,24,0,25);assert(rc_guard_check(&g,25,0)==RC_GUARD_NEAR1);
    rc_guard_update(&g,1,-1,7,30);assert(rc_guard_check(&g,30,0)==RC_GUARD_INVALID1);
    sample(&g,50);rc_guard_update(&g,0,60,0,80);
    assert(rc_guard_check(&g,80,1)==RC_GUARD_UNSTABLE);
    for(i=0;i<3;i++) rc_guard_update(&g,0,60,0,90+i);
    assert(!rc_guard_check(&g,92,0));assert(rc_guard_check(&g,92,1)==RC_GUARD_OUTSIDE);
    assert(rc_guard_check(&g,400,0)==RC_GUARD_STALE0);
    /* After a long gap, two old good samples cannot satisfy stability. */
    rc_guard_update(&g,0,40,0,500);assert(g.sample[0].count==1);
    sample(&g,0xfffffff0u);assert(!rc_guard_check(&g,5,1));
    puts("PASS guard: explicit configuration, invalid/stale/raw-near cut, stability, wraparound");
    rc_control_init(&c,0);assert(rc_control_command(&c,&f,0));
    f.type=RC_CLAMP;f.seq=2;f.left=1600;f.right=1;
    assert(rc_control_command(&c,&f,1));assert(c.clamp_us==1600);
    assert(!rc_control_command(&c,&f,2)); /* replay cannot change/renew the clamp */
    f.type=RC_WORK;f.seq=3;f.left=450;f.right=2;
    assert(rc_control_command(&c,&f,3));assert(c.test_mode==RC_WORK_SPRAY_A && c.upper_output==3 && c.clamp_us==1600);
    f.type=RC_UPPER;f.seq=3;f.left=0;f.right=0;
    assert(rc_control_command(&c,&f,50));assert(c.upper_output==3);
    f.type=RC_DRIVE;f.seq=4;f.left=10;
    assert(!rc_control_command(&c,&f,60));
    rc_control_tick(&c,301);assert(!c.armed && !c.upper_output && !c.test_mode && !c.clamp_us);
    f.type=RC_ARM;f.seq=5;f.left=f.right=0;assert(rc_control_command(&c,&f,400));
    f.type=RC_CLAMP;f.seq=6;f.left=1600;f.right=1;assert(rc_control_command(&c,&f,400));
    f.type=RC_WORK;f.seq=6;f.left=10001;f.right=0;assert(!rc_control_command(&c,&f,401));
    f.left=450;assert(rc_control_command(&c,&f,401));assert(c.test_mode==RC_WORK_MOVE_A && !c.upper_output);
    f.type=RC_STOP;f.seq=7;f.left=f.right=0;assert(rc_control_command(&c,&f,402));assert(!c.test_mode);
    puts("PASS work: retained clamp command, replay rejection, local pump ownership, bounded travel, lease and STOP");
    return 0;
}
