#ifndef RC_SENSOR_GUARD_H
#define RC_SENSOR_GUARD_H
#include <stdint.h>
/* Explicit, volatile calibration. A reset never enables guarded operation. */
enum { RC_GCFG_RESET=0, RC_GCFG_TARGET_MIN=1, RC_GCFG_TARGET_MAX=2,
       RC_GCFG_FRONT_MIN=3, RC_GCFG_REAR_MIN=4, RC_GCFG_MAX_AGE=5,
       RC_GCFG_SPREAD=6, RC_GCFG_COMMIT=7 };
enum { RC_GUARD_OK=0, RC_GUARD_UNCONFIGURED=1, RC_GUARD_DISABLED=2,
       RC_GUARD_STALE0=3, RC_GUARD_STALE1=4, RC_GUARD_STALE2=5,
       RC_GUARD_INVALID0=6, RC_GUARD_INVALID1=7, RC_GUARD_INVALID2=8,
       RC_GUARD_NEAR0=9, RC_GUARD_NEAR1=10, RC_GUARD_NEAR2=11,
       RC_GUARD_UNSTABLE=12, RC_GUARD_OUTSIDE=13 };
#define RC_GUARD_CONFIGURED 1u
#define RC_GUARD_ENABLED 2u
#define RC_GUARD_DRIVE_OK 4u
#define RC_GUARD_SPRAY_OK 8u
#define RC_GUARD_TAG 0x4000u
typedef struct {
    int16_t raw, window[3], status;
    uint32_t at;
    uint8_t seen, count, next;
} rc_guard_sample_t;
typedef struct {
    uint16_t target_min, target_max, front_min, rear_min, max_age, spread;
    uint8_t configured, enabled, fields;
    rc_guard_sample_t sample[3];
} rc_guard_t;
void rc_guard_init(rc_guard_t *g);
int rc_guard_config(rc_guard_t *g, unsigned field, int value);
int rc_guard_enable(rc_guard_t *g, int enabled);
void rc_guard_update(rc_guard_t *g, unsigned id, int mm, int status, uint32_t now);
unsigned rc_guard_check(const rc_guard_t *g, uint32_t now, int spray);
uint16_t rc_guard_flags(const rc_guard_t *g, uint32_t now);
#endif
