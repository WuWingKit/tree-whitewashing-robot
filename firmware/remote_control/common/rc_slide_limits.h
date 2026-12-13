#ifndef RC_SLIDE_LIMITS_H
#define RC_SLIDE_LIMITS_H
#include "rc_protocol.h"
#include <stdbool.h>
#define RC_LIMIT_DEBOUNCE_MS 20u
typedef struct {
    uint32_t changed[2];
    uint8_t raw, stable, blocked;
    bool initialized;
} rc_slide_limits_t;
/* A raw open contact blocks at once. Both assertion for calibration and
 * release of a block require 20 ms of unchanged input. */
static inline void rc_slide_limits_sample(rc_slide_limits_t *s, uint8_t raw, uint32_t now) {
    raw &= 3u;
    if(!s->initialized) {
        s->initialized=true;s->raw=raw;s->blocked=raw;s->stable=0;
        s->changed[0]=s->changed[1]=now;
    }
    for(unsigned n=0;n<2;++n) {
        const uint8_t bit=(uint8_t)(1u<<n);
        if((s->raw^raw)&bit) {s->raw^=bit;s->changed[n]=now;}
        if(raw&bit) s->blocked|=bit;
        if(now-s->changed[n]>=RC_LIMIT_DEBOUNCE_MS) {
            s->stable=(uint8_t)((s->stable&~bit)|(raw&bit));
            if(!(raw&bit)) s->blocked&=(uint8_t)~bit;
        }
    }
}
static inline uint16_t rc_slide_limits_flags(const rc_slide_limits_t *s) {
    return s->raw | ((uint16_t)s->stable<<2) | ((uint16_t)s->blocked<<4);
}
static inline bool rc_slide_limits_blocked(uint16_t flags, bool up) {
    return (flags&(up?RC_LIMIT_UP_BLOCKED:RC_LIMIT_DOWN_BLOCKED))!=0;
}
#endif
