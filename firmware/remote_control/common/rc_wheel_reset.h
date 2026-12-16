#pragma once
#include "rc_control.h"
#include "rc_wheel_pid.h"
#include <string.h>
/* Never arm, change targets or emit motor commands. The caller supplies a
 * measured stationary interval and the upper/mission interlocks. */
static bool rc_wheel_fault_reset(const rc_control_t *c,bool quiet,bool blocked,
                                uint8_t *fault,rc_wheel_pid_t pid[4],int16_t pwm[4]) {
    if(!quiet || blocked || c->armed || c->estop || c->test_mode || c->upper_output ||
       c->target[0] || c->target[1] || c->output[0] || c->output[1])return false;
    memset(pid,0,4*sizeof(*pid));memset(pwm,0,4*sizeof(*pwm));*fault=0;
    return true;
}
