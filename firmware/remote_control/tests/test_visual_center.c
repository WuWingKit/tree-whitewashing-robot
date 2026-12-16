#include "rc_visual_center.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static brown_result_t target(unsigned x,unsigned width) {
    brown_result_t r;memset(&r,0,sizeof r);r.count=1;
    r.boxes[0].x=(uint16_t)x;r.boxes[0].y=30;r.boxes[0].w=(uint16_t)width;r.boxes[0].h=60;r.boxes[0].reliable=true;r.boxes[0].horizontal_reliable=true;return r;
}
int main(void) {
    rc_visual_center_t s={0};brown_result_t r=target(60,40);unsigned i;
    assert(!rc_visual_in_window(999,1000,1100,true));
    assert(rc_visual_in_window(1000,1000,2276,true));
    assert(rc_visual_in_window(1000,1000,2999,true));
    assert(!rc_visual_in_window(1000,1000,3000,true));
    assert(rc_visual_in_window(1000,900,2499,false));
    assert(!rc_visual_in_window(1000,900,2500,false));
    assert(rc_visual_in_window(12,0xfffffff0u,30,true));
    assert(!rc_visual_in_window(0xfffffff0u,12,30,true));
    for(i=1;i<=2;i++){rc_visual_center_observe(&s,&r,160,120,2,i,100*i);assert(rc_visual_centered(&s,100*i)==(i==2));}
    assert(rc_visual_preview_aligned(&s,1476) && !rc_visual_preview_aligned(&s,2200));
    assert(s.error_permille==0);assert(rc_visual_centered(&s,699));assert(!rc_visual_centered(&s,700));
    rc_visual_center_observe(&s,&r,160,120,2,2,640);assert(!rc_visual_centered(&s,700));
    rc_visual_center_observe(&s,&r,160,120,2,4,1000);assert(s.streak==1);
    rc_visual_center_observe(&s,&r,160,120,2,4,1001);assert(s.streak==1);
    r=target(64,40);rc_visual_center_observe(&s,&r,160,120,2,5,1400);assert(s.streak==2 && s.error_permille==-25 && rc_visual_centered(&s,1400));
    r=target(65,40);rc_visual_center_observe(&s,&r,160,120,2,6,1450);assert(s.streak==0); /* 5 px > 4.8 px band. */
    r=target(65,39);rc_visual_center_observe(&s,&r,160,120,2,7,1460);assert(s.streak==1); /* 4.5 px remains inside the 4.8 px band. */
    memset(&s,0,sizeof s);
    r=target(60,40);for(i=7;i<=9;i++)rc_visual_center_observe(&s,&r,160,120,2,i,800+30*i);
    assert(rc_visual_centered(&s,1100));
    r.boxes[0].horizontal_reliable=false;rc_visual_center_observe(&s,&r,160,120,2,10,1120);assert(!rc_visual_centered(&s,1120));
    r=target(60,40);r.ambiguous=true;rc_visual_center_observe(&s,&r,160,120,2,11,1150);assert(!s.valid);
    r=target(60,40);rc_visual_center_observe(&s,&r,160,120,1,12,1200);assert(!s.valid && !s.seen);
    rc_visual_center_observe(&s,&r,160,120,2,20,1300);
    rc_visual_center_observe(&s,&r,160,120,2,19,1310);assert(!s.valid); /* Old frame is not a new confirmation. */
    memset(&s,0,sizeof s);r=target(120,80);
    for(i=1;i<=3;i++)rc_visual_center_observe(&s,&r,320,240,2,i,i*100);
    assert(rc_visual_centered(&s,300));
    r.count=0;rc_visual_center_observe(&s,&r,320,240,2,4,400);assert(!s.valid && !s.streak);
    memset(&s,0,sizeof s);r=target(60,40);r.boxes[0].y=0;r.boxes[0].h=120;
    r.boxes[0].reliable=false;r.boxes[0].clipped=true;r.boxes[0].clipped_vertical=true;r.boxes[0].incomplete=BROWN_INCOMPLETE_EDGE;
    for(i=1;i<=3;i++)rc_visual_center_observe(&s,&r,160,120,2,i,100*i);
    assert(rc_visual_centered(&s,300)); /* Top/bottom need not be visible. */
    r.boxes[0].clipped_horizontal=true;rc_visual_center_observe(&s,&r,160,120,2,4,400);assert(!s.valid);
    memset(&s,0,sizeof s);r=target(0,40);r.boxes[0].horizontal_reliable=false;r.boxes[0].right_support=1000;
    rc_visual_center_observe(&s,&r,160,120,2,1,100);assert(s.valid && !s.exact && s.direction_only && s.direction_sign==1 && !rc_visual_centered(&s,100));
    r=target(120,40);r.boxes[0].horizontal_reliable=false;r.boxes[0].left_support=1000;
    rc_visual_center_observe(&s,&r,160,120,2,2,200);assert(s.valid && s.direction_only && s.direction_sign==-1);
    r=target(0,160);r.boxes[0].horizontal_reliable=false;r.boxes[0].left_support=r.boxes[0].right_support=1000;
    rc_visual_center_observe(&s,&r,160,120,2,3,300);assert(!s.valid && !rc_visual_centered(&s,300));
    assert(rc_visual_reference_x2(160)==160u && rc_visual_reference_x2(320)==320u);
    memset(&s,0,sizeof s);r=target(43,41); /* Displayed center 96.5 is no longer the reference. */
    for(i=1;i<=2;i++)rc_visual_center_observe(&s,&r,160,120,2,i,100*i);
    assert(s.error_permille==103 && !rc_visual_centered(&s,200));
    puts("PASS visual center: normalized geometry, fresh frames, duplicates, stale data, reliability and camera role");
    return 0;
}
