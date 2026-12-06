#ifndef RC_WHEEL_PID_H
#define RC_WHEEL_PID_H
#include <stdbool.h>
#include "rc_protocol.h"

#define RC_WHEEL_WINDOW_MS 50u
#define RC_WHEEL_STALL_MS 650u
#define RC_WHEEL_MAX_SAMPLE_MS 150u

typedef struct {
    float integral;
    float previous;
    uint16_t no_progress_ms;
    int8_t direction;
} rc_wheel_pid_t;

typedef struct {
    uint16_t full_scale_cps;
    float kp,ki,kd;
} rc_wheel_pid_config_t;

bool rc_wheel_pid_step(rc_wheel_pid_t *wheel,const rc_wheel_pid_config_t *config,
                      int16_t request,int16_t cps,uint16_t elapsed_ms,int16_t *pwm);
#endif
