#include "rc_sensor_guard.h"
#include <string.h>
void rc_guard_init(rc_guard_t *g) {memset(g,0,sizeof(*g));}
int rc_guard_config(rc_guard_t *g,unsigned field,int value) {
    if(g->enabled) return 0;
    if(field==RC_GCFG_RESET && value==0) {rc_guard_init(g);return 1;}
    if(field==RC_GCFG_COMMIT) {
        if(value!=1 || g->fields!=0x3fu || g->target_min>=g->target_max) return 0;
        g->configured=1;return 1;
    }
    if(g->configured || field<1 || field>6) return 0;
    if(field==RC_GCFG_MAX_AGE) {
        if(value<50 || value>500) return 0;
        g->max_age=(uint16_t)value;
    } else if(field==RC_GCFG_SPREAD) {
        if(value<1 || value>30) return 0;
        g->spread=(uint16_t)value;
    } else {
        if(value<20 || value>255) return 0;
        if(field==RC_GCFG_TARGET_MIN) g->target_min=(uint16_t)value;
        else if(field==RC_GCFG_TARGET_MAX) g->target_max=(uint16_t)value;
        else if(field==RC_GCFG_FRONT_MIN) g->front_min=(uint16_t)value;
        else g->rear_min=(uint16_t)value;
    }
    g->fields|=(uint8_t)(1u<<(field-1u));return 1;
}
int rc_guard_enable(rc_guard_t *g,int enabled) {
    if(enabled && !g->configured) return 0;
    g->enabled=(uint8_t)(enabled!=0);return 1;
}
void rc_guard_update(rc_guard_t *g,unsigned id,int mm,int status,uint32_t now) {
    rc_guard_sample_t *s;
    if(id>2) return;
    s=&g->sample[id];
    if(s->seen && (uint32_t)(now-s->at)>g->max_age) s->count=s->next=0;
    s->seen=1;s->at=now;s->raw=(int16_t)mm;s->status=(int16_t)status;
    if(status || mm<20 || mm>255) {s->count=s->next=0;return;}
    s->window[s->next]=(int16_t)mm;s->next=(uint8_t)((s->next+1u)%3u);
    if(s->count<3) s->count++;
}
static int median(const int16_t *v) {
    int a=v[0],b=v[1],c=v[2],t;
    if(a>b) {t=a;a=b;b=t;}
    if(b>c) {t=b;b=c;c=t;}
    if(a>b) b=a;
    return b;
}
unsigned rc_guard_check(const rc_guard_t *g,uint32_t now,int spray) {
    unsigned i;int minimum;
    if(!g->configured) return RC_GUARD_UNCONFIGURED;
    if(!g->enabled) return RC_GUARD_DISABLED;
    for(i=0;i<3;i++) {
        const rc_guard_sample_t *s=&g->sample[i];
        if(!s->seen || (uint32_t)(now-s->at)>=g->max_age) return RC_GUARD_STALE0+i;
        if(s->status || s->raw<20 || s->raw>255) return RC_GUARD_INVALID0+i;
        minimum=i==0?g->target_min:i==1?g->front_min:g->rear_min;
        /* Raw near readings stop immediately; a median must not hide a collision. */
        if(s->raw<minimum) return RC_GUARD_NEAR0+i;
        if(s->count<3) return RC_GUARD_UNSTABLE;
    }
    if(spray) {
        const rc_guard_sample_t *s=&g->sample[0];int low=s->window[0],high=low,m;
        for(i=1;i<3;i++) {if(s->window[i]<low) low=s->window[i];if(s->window[i]>high) high=s->window[i];}
        if(high-low>g->spread) return RC_GUARD_UNSTABLE;
        m=median(s->window);
        if(m<g->target_min || m>g->target_max || s->raw>g->target_max) return RC_GUARD_OUTSIDE;
    }
    return RC_GUARD_OK;
}
uint16_t rc_guard_flags(const rc_guard_t *g,uint32_t now) {
    unsigned i;uint16_t flags=RC_GUARD_TAG;
    if(g->configured) flags|=RC_GUARD_CONFIGURED;
    if(g->enabled) flags|=RC_GUARD_ENABLED;
    if(!rc_guard_check(g,now,0)) flags|=RC_GUARD_DRIVE_OK;
    if(!rc_guard_check(g,now,1)) flags|=RC_GUARD_SPRAY_OK;
    for(i=0;i<3;i++) {
        const rc_guard_sample_t *s=&g->sample[i];
        if(s->seen && !s->status && s->raw>=20 && s->raw<=255 && (uint32_t)(now-s->at)<g->max_age)
            flags|=(uint16_t)(16u<<i);
    }
    return flags;
}
