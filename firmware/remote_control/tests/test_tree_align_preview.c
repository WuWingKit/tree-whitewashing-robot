#include <assert.h>
#include <stdio.h>
#include "rc_tree_align_preview.h"

static rc_align_samples_t readings(int16_t a,int16_t b,int16_t c) {
    rc_align_samples_t s={0};
    rc_align_sample(&s,100,10,100,a,true);
    rc_align_sample(&s,250,11,250,b,true);
    rc_align_sample(&s,400,12,400,c,true);
    return s;
}
int main(void) {
    rc_align_samples_t s=readings(218,191,192);
    rc_align_plan_t p=rc_align_preview(&s,420,32,0,110,10,100);
    assert(p.decision==RC_ALIGN_IN_BAND && p.median_mm==192 && p.radius_mm==0);
    assert(rc_align_samples_after(&s,9) && !rc_align_samples_after(&s,10));
    assert(rc_align_preview(&s,749,32,0,110,10,100).decision==RC_ALIGN_IN_BAND);
    assert(rc_align_preview(&s,750,32,0,110,10,100).decision==RC_ALIGN_NEED_DATA);
    s=readings(213,215,211);
    p=rc_align_preview(&s,420,32,0,110,10,100);
    assert(p.decision==RC_ALIGN_RIGHT && p.radius_mm>100 && p.error_mm>0);
    assert(rc_align_preview(&s,420,32,0,110,10,150).decision==RC_ALIGN_REENTER);
    assert(rc_align_preview(&s,420,32,0,80,10,100).decision==RC_ALIGN_REENTER);
    assert(rc_align_preview(&s,420,32,0,10,10,100).decision==RC_ALIGN_REENTER);
    assert(rc_align_preview(&s,420,32,20,110,10,100).decision==RC_ALIGN_IN_BAND);
    assert(rc_align_preview(&s,420,26,0,110,10,100).decision==RC_ALIGN_NEED_DATA);
    s=readings(169,171,175);
    assert(rc_align_preview(&s,420,25,0,110,10,100).decision==RC_ALIGN_LEFT);
    rc_align_sample(&s,421,12,400,171,true);
    assert(s.count==3 && s.at[2]==400);
    rc_align_sample(&s,450,13,450,0,false);
    assert(rc_align_preview(&s,450,25,0,110,10,100).decision==RC_ALIGN_NEED_DATA);
    rc_align_sample(&s,500,14,500,600,true);
    assert(s.count==0);

    rc_align_sample(&s,800,0xfffeu,800,190,true);
    rc_align_sample(&s,900,0xffffu,900,191,true);
    rc_align_sample(&s,1000,0,1000,193,true);
    assert(rc_align_samples_after(&s,0xfffdu) && !rc_align_samples_after(&s,0xffffu));
    rc_align_sample(&s,1100,0xffffu,1100,193,true);
    assert(s.count==1); /* previous MCU sequence cannot share the current window */
    rc_align_sample(&s,1450,0,1450,193,true);
    assert(s.count==1); /* data gaps invalidate the preceding window */
    puts("Tree alignment preview: median, direction, radius, reach, bias, freshness and target sequence passed.");
    return 0;
}
