#pragma once
#include <stdint.h>

enum rc_arm_result { RC_ARM_PENDING, RC_ARM_OK, RC_ARM_FAILED };
static inline enum rc_arm_result rc_arm_result_at(uint32_t now, uint32_t started,
        uint16_t requested, uint16_t reported, int armed) {
    if (now-started>=200u) return RC_ARM_FAILED;
    /* No other control frames are sent before this specific ACK. */
    return armed && reported==requested ? RC_ARM_OK : RC_ARM_PENDING;
}

/* Skip large JSON allocations between ARM and its ACK or timeout. */
static inline int rc_snapshot_due(uint32_t now,uint32_t previous,int pending,
                                  int changed,int bench) {
    return !pending && (changed || now-previous >= (bench ? 80u : 450u));
}

/* A concurrent refresh can fall between sampling time and taking the lock. */
static inline int rc_preview_fresh(uint32_t now,uint32_t at,uint32_t duration) {
    return (int32_t)(now-at)<(int32_t)duration;
}
