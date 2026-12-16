#include "rc_wheel_reset.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
    rc_control_t c={0},saved;
    rc_wheel_pid_t pid[4];int16_t pwm[4];uint8_t fault=15;
    memset(pid,1,sizeof pid);memset(pwm,1,sizeof pwm);saved=c;
    assert(!rc_wheel_fault_reset(&c,false,false,&fault,pid,pwm));assert(fault==15);
    assert(!rc_wheel_fault_reset(&c,true,true,&fault,pid,pwm));assert(fault==15);
    for(unsigned i=0;i<6;i++) {
        c=saved;
        if(i==0)c.armed=1;
        if(i==1)c.estop=1;
        if(i==2)c.target[0]=1;
        if(i==3)c.output[1]=1;
        if(i==4)c.test_mode=1;
        if(i==5)c.upper_output=1;
        assert(!rc_wheel_fault_reset(&c,true,false,&fault,pid,pwm));assert(fault==15);
    }
    c=saved;assert(rc_wheel_fault_reset(&c,true,false,&fault,pid,pwm));
    assert(!memcmp(&c,&saved,sizeof c) && !c.armed && !fault);
    for(unsigned i=0;i<4;i++) {
        const rc_wheel_pid_t zero={0};assert(!memcmp(&pid[i],&zero,sizeof zero));assert(pwm[i]==0);
    }
    puts("PASS wheel reset: disarmed, zero targets and outputs, idle/quiet guards, PID clear without control changes");
    return 0;
}
