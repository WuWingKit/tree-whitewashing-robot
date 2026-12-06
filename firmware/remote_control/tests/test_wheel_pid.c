#include <assert.h>
#include <stdio.h>
#include "rc_wheel_pid.h"

int main(void) {
    const rc_wheel_pid_config_t config={1200,0.6f,1.1f,0.25f};
    rc_wheel_pid_t slow={0},fast={0},backward={0};
    int16_t slow_pwm,fast_pwm,backward_pwm;
    assert(rc_wheel_pid_step(&slow,&config,300,300,50,&slow_pwm));
    assert(rc_wheel_pid_step(&fast,&config,300,850,50,&fast_pwm));
    assert(slow_pwm>300 && fast_pwm<300 && slow_pwm>fast_pwm);
    assert(rc_wheel_pid_step(&backward,&config,-300,-300,50,&backward_pwm));
    assert(backward_pwm==-slow_pwm);
    assert(!rc_wheel_pid_step(&backward,&config,-300,200,50,&backward_pwm));
    assert(backward_pwm==0);
    for(int n=0;n<12;++n) {
        assert(rc_wheel_pid_step(&slow,&config,600,0,50,&slow_pwm));
        assert(slow_pwm==RC_MAX_DUTY);
    }
    assert(!rc_wheel_pid_step(&slow,&config,600,0,50,&slow_pwm));
    assert(slow_pwm==0 && slow.no_progress_ms==650);
    assert(rc_wheel_pid_step(&slow,&config,0,250,50,&slow_pwm));
    assert(slow_pwm==0 && slow.integral==0 && slow.no_progress_ms==0);
    assert(!rc_wheel_pid_step(&slow,&config,200,200,151,&slow_pwm));
    assert(slow_pwm==0);
    puts("Wheel PID: speed correction, reverse symmetry, saturation, stall, reset and timing passed.");
    return 0;
}
