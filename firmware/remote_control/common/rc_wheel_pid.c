#include "rc_wheel_pid.h"

bool rc_wheel_pid_step(rc_wheel_pid_t *wheel,const rc_wheel_pid_config_t *config,
                      int16_t request,int16_t cps,uint16_t elapsed_ms,int16_t *pwm) {
    *pwm=0;
    if(!request) {
        *wheel=(rc_wheel_pid_t){0};
        return true;
    }
    if(!elapsed_ms || elapsed_ms>RC_WHEEL_MAX_SAMPLE_MS || !config->full_scale_cps ||
       request>RC_MAX_DUTY || request<-RC_MAX_DUTY) return false;
    const int direction=request>0?1:-1;
    if(direction!=wheel->direction) {
        *wheel=(rc_wheel_pid_t){0};
        wheel->direction=(int8_t)direction;
    }
    const int forward_cps=direction*cps;
    if(forward_cps<-40) return false;
    if(forward_cps<=0) {
        wheel->no_progress_ms=(uint16_t)(wheel->no_progress_ms+elapsed_ms);
        if(wheel->no_progress_ms>=RC_WHEEL_STALL_MS) return false;
    } else {
        wheel->no_progress_ms=0;
    }
    const float wanted=(float)(direction*request);
    const float measured=(float)forward_cps*(float)RC_MAX_DUTY/config->full_scale_cps;
    const float error=wanted-measured;
    /* CODBOT-style independent P/I/D terms with feed-forward and no derivative
       kick when the requested speed changes. All terms here are PWM permille. */
    const float derivative=wheel->previous-measured;
    float candidate=wheel->integral+config->ki*error*(float)elapsed_ms/1000.0f;
    if(candidate>RC_MAX_DUTY) candidate=RC_MAX_DUTY;
    if(candidate<-RC_MAX_DUTY) candidate=-RC_MAX_DUTY;
    const float base=wanted+config->kp*error+config->kd*derivative;
    const float trial=base+candidate;
    if((trial>=0 && trial<=RC_MAX_DUTY) || (trial>RC_MAX_DUTY && error<0) ||
       (trial<0 && error>0)) wheel->integral=candidate;
    float output=base+wheel->integral;
    if(output<0) output=0;
    if(output>RC_MAX_DUTY) output=RC_MAX_DUTY;
    wheel->previous=measured;
    *pwm=(int16_t)(direction*(int)(output+0.5f));
    return true;
}
