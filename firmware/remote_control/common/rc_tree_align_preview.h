#ifndef RC_TREE_ALIGN_PREVIEW_H
#define RC_TREE_ALIGN_PREVIEW_H
#include <stdbool.h>
#include <stdint.h>
#include "rc_protocol.h"

/* Three fresh stationary readings, in the current ToF frame sequence. */
#define RC_ALIGN_WINDOW_MS 750u
#define RC_ALIGN_LATEST_MS 350u
typedef struct {
    uint32_t at[3];
    int16_t mm[3];
    uint16_t seq[3];
    uint8_t count;
} rc_align_samples_t;

typedef enum {
    RC_ALIGN_NEED_DATA, RC_ALIGN_IN_BAND, RC_ALIGN_LEFT, RC_ALIGN_RIGHT, RC_ALIGN_REENTER
} rc_align_decision_t;

typedef struct {
    rc_align_decision_t decision;
    float median_mm, target_mm, error_mm, radius_mm;
} rc_align_plan_t;

static inline void rc_align_sample(rc_align_samples_t *s, uint32_t now, uint16_t seq,
                                   uint32_t at, int16_t mm, bool valid) {
    if (!valid || now-at>=RC_ALIGN_LATEST_MS || mm<RC_TOF_MIN_MM || mm>500 ||
        mm>RC_TOF_MAX_REPORTED_MM) {
        s->count=0;
        return;
    }
    if (s->count) {
        const uint16_t delta=(uint16_t)(seq-s->seq[s->count-1]);
        if (!delta) return;
        if (delta>=0x8000u || at-s->at[s->count-1]>=RC_ALIGN_LATEST_MS) s->count=0;
    }
    if (s->count==3) {
        s->mm[0]=s->mm[1];s->mm[1]=s->mm[2];
        s->at[0]=s->at[1];s->at[1]=s->at[2];
        s->seq[0]=s->seq[1];s->seq[1]=s->seq[2];
        s->count=2;
    }
    s->mm[s->count]=mm;
    s->seq[s->count]=seq;
    s->at[s->count++]=at;
}

static inline bool rc_align_samples_after(const rc_align_samples_t *s, uint16_t since) {
    if(s->count!=3) return false;
    const uint16_t delta=(uint16_t)(s->seq[0]-since);
    return delta>0 && delta<0x8000u;
}

/* Front auxiliary station, using the two-arc geometry from the handoff.
 * A result covers geometric feasibility only. It never authorizes motion. */
static inline rc_align_plan_t rc_align_preview(const rc_align_samples_t *s, uint32_t now,
                                               unsigned diameter, int bias_mm,
                                               unsigned remaining_mm, unsigned reserve_mm,
                                               unsigned min_radius_mm) {
    rc_align_plan_t p={RC_ALIGN_NEED_DATA,0,0,0,0};
    if ((diameter!=25 && diameter!=32) || !min_radius_mm ||
        s->count!=3 || now-s->at[0]>=RC_ALIGN_WINDOW_MS ||
        now-s->at[2]>=RC_ALIGN_LATEST_MS) return p;

    int a=s->mm[0],b=s->mm[1],c=s->mm[2];
    if(a>b) {const int temp=a;a=b;b=temp;}
    if(b>c) b=c;
    p.median_mm=(float)(a>b?a:b);
    p.target_mm=207.31f-(float)diameter*0.5f;
    p.error_mm=p.median_mm-(float)bias_mm-p.target_mm;
    const float error=p.error_mm<0?-p.error_mm:p.error_mm;
    if(error<=5.0f) {
        p.decision=RC_ALIGN_IN_BAND;
        return p;
    }
    p.decision=RC_ALIGN_REENTER;
    if(remaining_mm<=reserve_mm) return p;
    const float span=(float)(remaining_mm-reserve_mm);
    p.radius_mm=(span*span+error*error)/(4.0f*error);
    if(error>span*0.25f || p.radius_mm<(float)min_radius_mm) return p;
    p.decision=p.error_mm>0?RC_ALIGN_RIGHT:RC_ALIGN_LEFT;
    return p;
}
#endif
