#include "rc_visual_center.h"
#include <string.h>
unsigned rc_visual_reference_x2(unsigned width) {
    return (width*2u*RC_VISUAL_CENTER_REFERENCE_BP+5000u)/10000u;
}
static bool same_target(const brown_box_t *a,const brown_box_t *b) {
    unsigned x0=a->x>b->x?a->x:b->x,y0=a->y>b->y?a->y:b->y;
    unsigned x1=a->x+a->w<b->x+b->w?a->x+a->w:b->x+b->w;
    unsigned y1=a->y+a->h<b->y+b->h?a->y+a->h:b->y+b->h;
    uint32_t overlap,total;
    if(x1<=x0||y1<=y0)return false;
    overlap=(x1-x0)*(y1-y0);total=(uint32_t)a->w*a->h+(uint32_t)b->w*b->h-overlap;
    return overlap*100u>=total*40u;
}
void rc_visual_center_observe(rc_visual_center_t *s,const brown_result_t *r,
                             unsigned w,unsigned h,unsigned camera,uint32_t seq,uint32_t now) {
    bool continuing,clip_left,clip_right;int error;unsigned streak;
    if(!s)return;
    if(camera!=2u || w<3u || h<3u || w>320u || h>240u){memset(s,0,sizeof *s);return;}
    if(s->seen && seq==s->sequence)return; /* Duplicate images never refresh age. */
    if(s->seen && (int32_t)(seq-s->sequence)<0){s->valid=false;s->streak=0;return;}
    continuing=s->valid && now-s->at_ms<RC_VISUAL_CENTER_GAP_MS && s->width==w && s->height==h;
    streak=s->streak;s->seen=true;s->sequence=seq;s->at_ms=now;s->width=w;s->height=h;s->valid=false;s->streak=0;
    s->exact=false;s->direction_only=false;s->direction_sign=0;
    if(!r || r->ambiguous || r->count!=1u || (r->boxes[0].incomplete&BROWN_INCOMPLETE_GROWTH) ||
       !r->boxes[0].w || !r->boxes[0].h || (unsigned)r->boxes[0].x+r->boxes[0].w>w ||
       (unsigned)r->boxes[0].y+r->boxes[0].h>h)return;
    continuing=continuing && same_target(&s->box,&r->boxes[0]);
    s->box=r->boxes[0];
    clip_left=s->box.x<=2u;clip_right=(unsigned)s->box.x+s->box.w+2u>=w;
    s->exact=s->box.horizontal_reliable && !s->box.clipped_horizontal && !clip_left && !clip_right;
    if(!s->exact) {
        /* With only one side clipped, the full center's exact coordinate is
         * unknown, but its side relative to the image midpoint is bounded.
         * The console rotates raw camera 2 by 180 degrees. */
        if(clip_left && !clip_right && s->box.right_support>=250u &&
           2u*w-2u*s->box.x-s->box.w>=rc_visual_reference_x2(w))s->direction_sign=1;
        else if(clip_right && !clip_left && s->box.left_support>=250u &&
                2u*w-2u*s->box.x-s->box.w<=rc_visual_reference_x2(w))s->direction_sign=-1;
        else return;
        s->direction_only=true;
    }
    s->valid=true;
    /* Compare in exact half-pixel units before quantizing the report. */
    error=2*(int)w-(2*(int)s->box.x+(int)s->box.w)-(int)rc_visual_reference_x2(w);
    s->error_permille=(int16_t)(error*500/(int)w);
    if(s->exact && (unsigned)(error<0?-error:error)*500u<=w*RC_VISUAL_CENTER_BAND_PERMILLE)
        s->streak=(uint8_t)(continuing && streak<RC_VISUAL_CENTER_FRAMES?streak+1u:
                           continuing?RC_VISUAL_CENTER_FRAMES:1u);
}
bool rc_visual_center_fresh(const rc_visual_center_t *s,uint32_t now) {
    return s && s->valid && now-s->at_ms<RC_VISUAL_CENTER_FRESH_MS;
}
bool rc_visual_centered(const rc_visual_center_t *s,uint32_t now) {
    return rc_visual_center_fresh(s,now) && s->exact && s->streak>=RC_VISUAL_CENTER_FRAMES;
}
