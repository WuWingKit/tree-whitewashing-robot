#ifndef RC_SLIDE_PULSES_H
#define RC_SLIDE_PULSES_H
#include <stdint.h>
#include <stdbool.h>
/* PWM2 emits a rising edge at compare and returns LOW at update. Count each
 * completed period, including an unserviced update and a final partial HIGH
 * period when an external limit stops the timer. No requested pulses are added. */
typedef struct {
    uint32_t emitted;
    uint16_t target; /* zero = legacy held motion */
    bool active, limited, direction_a;
} rc_slide_pulses_t;
static inline void rc_slide_pulses_begin(rc_slide_pulses_t *p,bool a,uint16_t target) {
    *p=(rc_slide_pulses_t){0,target,true,false,a};
}
static inline bool rc_slide_pulses_period(rc_slide_pulses_t *p) {
    if(!p->active) return false;
    ++p->emitted;
    if(p->target && p->emitted>=p->target) {p->active=false;return true;}
    return false;
}
static inline void rc_slide_pulses_halt(rc_slide_pulses_t *p,bool update_pending,bool high,bool limit) {
    if(p->active) {
        p->emitted+=(update_pending?1u:0u)+(high?1u:0u);
        if(p->target && p->emitted>p->target) p->emitted=p->target;
        p->active=false;p->limited=limit;
    }
}
#endif
