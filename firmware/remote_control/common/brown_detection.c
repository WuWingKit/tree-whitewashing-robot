#include "brown_detection.h"
#include "brown_profile.h"
#include <string.h>
#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
/* The ESP has one vision worker. A fixed sleep per row block adds hundreds
 * of ticks at QVGA. Keep the same preemption points, but budget by elapsed
 * time instead of image size. Higher priority tasks can still preempt us. */
static void brown_yield(void) {
    static TickType_t last;
    const TickType_t now=xTaskGetTickCount();
    if((TickType_t)(now-last)>=pdMS_TO_TICKS(5)) {
        vTaskDelay(1);
        last=xTaskGetTickCount();
    }
}
#define BROWN_YIELD() brown_yield()
#else
#define BROWN_YIELD() ((void)0)
#endif

static void hsv_at(const uint8_t *p,bool swap,int *hue,int *saturation,int *value) {
    int r=p[swap?2:0],g=p[1],b=p[swap?0:2];
    int high=r>g?r:g,low=r<g?r:g,d,h;
    if(b>high)high=b;
    if(b<low)low=b;
    d=high-low;
    *value=high;*saturation=high?255*d/high:0;
    if(!d){*hue=0;return;}
    if(high==r) {h=30*(g-b)/d;if(h<0)h+=180;}
    else if(high==g)h=60+30*(b-r)/d;
    else h=120+30*(r-g)/d;
    *hue=h;
}
static bool strict_seed(int h,int s,int v) {
    return h>=BROWN_SEED_H_MIN && h<=BROWN_H_MAX &&
           s>=BROWN_S_MIN && s<=BROWN_S_MAX && v>=BROWN_V_MIN && v<=BROWN_V_MAX;
}
static bool is_seed(const uint8_t *p,bool swap) {
    int h,s,v;hsv_at(p,swap,&h,&s,&v);
    /* Shadow can cross hue zero through JPEG/white-balance rounding. This
     * extra branch is confined to dim, moderately chromatic warm pixels;
     * dense vertical geometry is checked before it can select a target. */
    return strict_seed(h,s,v) ||
        ((h<=22 || h>=174) && s>=35 && s<=150 && v>=35 && v<=170);
}
static void morph(const uint8_t *in,uint8_t *out,unsigned w,unsigned h,bool dilate) {
    unsigned x,y;
    memset(out,0,(size_t)w*h);
    for(y=1;y+1<h;y++) { for(x=1;x+1<w;x++) {
        size_t i=(size_t)y*w+x;
        unsigned sum=in[i-w-1]+in[i-w]+in[i-w+1]+in[i-1]+in[i]+in[i+1]+in[i+w-1]+in[i+w]+in[i+w+1];
        out[i]=(uint8_t)(dilate?sum>0:sum==9);
    } if((y&7u)==7u)BROWN_YIELD(); }
}
static void clean_seed(uint8_t *mask,uint8_t *tmp,unsigned w,unsigned h) {
    /* A radius-two opening separates narrow skin/color bridges before
       connected-component selection. Preserve distinct target components. */
    morph(mask,tmp,w,h,false);morph(tmp,mask,w,h,false);
    morph(mask,tmp,w,h,true);morph(tmp,mask,w,h,true);
    morph(mask,tmp,w,h,true);morph(tmp,mask,w,h,false);
}
static uint32_t flood(uint8_t *plane,unsigned w,unsigned h,uint32_t start,uint32_t *queue) {
    uint32_t head=0,tail=1;queue[0]=start;plane[start]=0;
    while(head<tail) {
        if((head&1023u)==1023u)BROWN_YIELD();
        uint32_t at=queue[head++],x=at%w,y=at/w;
#define BROWN_ADD(n) do {uint32_t next=(n);if(plane[next]){plane[next]=0;queue[tail++]=next;}} while(0)
        if(x)BROWN_ADD(at-1u);
        if(x+1u<w)BROWN_ADD(at+1u);
        if(y)BROWN_ADD(at-w);
        if(y+1u<h)BROWN_ADD(at+w);
#undef BROWN_ADD
    }
    return tail;
}
static brown_box_t measure(const uint32_t *queue,uint32_t n,unsigned w,unsigned h) {
    brown_box_t b;unsigned i,x0=w,y0=h,x1=0,y1=0;uint64_t sx=0,sy=0;
    memset(&b,0,sizeof b);
    for(i=0;i<n;i++) {
        unsigned x=queue[i]%w,y=queue[i]/w;sx+=x;sy+=y;
        if(x<x0)x0=x;
        if(x>x1)x1=x;
        if(y<y0)y0=y;
        if(y>y1)y1=y;
    }
    b.x=(uint16_t)x0;b.y=(uint16_t)y0;b.w=(uint16_t)(x1-x0+1u);b.h=(uint16_t)(y1-y0+1u);b.pixels=n;
    b.centroid_x_q8=(uint32_t)(sx*256u/n)+128u;b.centroid_y_q8=(uint32_t)(sy*256u/n)+128u;
    b.clipped_horizontal=x0<=2u||x1+3u>=w;
    b.clipped_vertical=y0<=2u||y1+3u>=h;
    b.clipped=b.clipped_horizontal||b.clipped_vertical;
    return b;
}
static uint16_t boundary_support(const uint8_t *rgb,const uint8_t *mask,unsigned w,unsigned h) {
    unsigned x,y,boundary=0,strong=0;
    for(y=1;y+1<h;y++)for(x=1;x+1<w;x++) {
        size_t at=(size_t)y*w+x;unsigned d,k,best=0;
        const int dx[4]={-1,1,0,0},dy[4]={0,0,-1,1};
        if(!mask[at] || (mask[at-1]&&mask[at+1]&&mask[at-w]&&mask[at+w]))continue;
        boundary++;
        for(d=0;d<4;d++)if(!mask[(size_t)((int)y+dy[d])*w+(unsigned)((int)x+dx[d])]) {
            int xx=(int)x+2*dx[d],yy=(int)y+2*dy[d];unsigned difference=0;
            if(xx<0||yy<0||xx>=(int)w||yy>=(int)h)continue;
            for(k=0;k<3;k++){int delta=(int)rgb[3u*at+k]-rgb[3u*((size_t)yy*w+(unsigned)xx)+k];difference+=(unsigned)(delta<0?-delta:delta);}
            if(difference>best)best=difference;
        }
        if(best>=45u)strong++;
    }
    return boundary?(uint16_t)(strong*1000u/boundary):0;
}
static uint16_t horizontal_support(const uint8_t *rgb,const uint8_t *mask,unsigned w,brown_box_t *box) {
    unsigned y,rows=0,left_strong=0,right_strong=0,tolerance=box->w/5u;
    if(tolerance<2u)tolerance=2u;
    for(y=box->y;y<(unsigned)box->y+box->h;y++) {
        unsigned left=box->x,right=box->x+box->w-1u,k,ld=0,rd=0;
        while(left<=right && !mask[(size_t)y*w+left])left++;
        if(left>right)continue;
        while(right>left && !mask[(size_t)y*w+right])right--;
        rows++;
        if((right-left+1u)*100u<box->w*60u)continue;
        for(k=0;k<3u;k++) {
            int a=left>=2u?(int)rgb[3u*((size_t)y*w+left)+k]-rgb[3u*((size_t)y*w+left-2u)+k]:0;
            int b=right+2u<w?(int)rgb[3u*((size_t)y*w+right)+k]-rgb[3u*((size_t)y*w+right+2u)+k]:0;
            ld+=(unsigned)(a<0?-a:a);rd+=(unsigned)(b<0?-b:b);
        }
        if(ld>=30u && left<=box->x+tolerance)left_strong++;
        if(rd>=30u && right+tolerance>=box->x+box->w-1u)right_strong++;
    }
    box->left_support=rows?(uint16_t)(left_strong*1000u/rows):0;
    box->right_support=rows?(uint16_t)(right_strong*1000u/rows):0;
    return box->left_support<box->right_support?box->left_support:box->right_support;
}
static void eroded_core(const uint8_t *mask,uint8_t *out,unsigned w,unsigned h,unsigned radius) {
    unsigned x,y,xx,yy;memset(out,0,(size_t)w*h);
    for(y=radius;y+radius<h;y++) { for(x=radius;x+radius<w;x++) {
        bool inside=true;
        for(yy=y-radius;inside && yy<=y+radius;yy++)for(xx=x-radius;xx<=x+radius;xx++)if(!mask[(size_t)yy*w+xx]){inside=false;break;}
        out[(size_t)y*w+x]=(uint8_t)inside;
    } if((y&7u)==7u)BROWN_YIELD(); }
}
static void coherent_region(uint8_t *mask,uint8_t *tmp,uint32_t *queue,unsigned w,unsigned h,unsigned radius) {
    uint32_t best=0,best_start=0,n;size_t i;unsigned x,y,xx,yy;
    eroded_core(mask,tmp,w,h,radius);
    for(i=0;i<(size_t)w*h;i++)if(tmp[i]){n=flood(tmp,w,h,(uint32_t)i,queue);if(n>best){best=n;best_start=(uint32_t)i;}}
    if(!best)return;
    eroded_core(mask,tmp,w,h,radius);n=flood(tmp,w,h,best_start,queue);
    memset(tmp,0,(size_t)w*h);for(i=0;i<n;i++)tmp[queue[i]]=1;
    /* Restore only observed pixels within the dominant interior's radius.
     * The mask never gains pixels outside the measured color region. */
    for(y=0;y<h;y++)for(x=0;x<w;x++)if(mask[(size_t)y*w+x]) {
        bool close=false;unsigned xmin=x>radius?x-radius:0,ymin=y>radius?y-radius:0;
        for(yy=ymin;!close && yy<h && yy<=y+radius;yy++)for(xx=xmin;xx<w && xx<=x+radius;xx++)if(tmp[(size_t)yy*w+xx]){close=true;break;}
        mask[(size_t)y*w+x]=(uint8_t)close;
    }
}
static int32_t turn(uint32_t a,uint32_t b,uint32_t c,unsigned w) {
    int32_t ax=(int32_t)(a%w),ay=(int32_t)(a/w),bx=(int32_t)(b%w),by=(int32_t)(b/w);
    return (bx-ax)*((int32_t)(c/w)-ay)-(by-ay)*((int32_t)(c%w)-ax);
}
static unsigned gcd_unsigned(unsigned a,unsigned b) {
    while(b){unsigned remainder=a%b;a=b;b=remainder;}return a;
}
static bool substantial_concavity(const uint8_t *mask,unsigned w,unsigned h,uint32_t pixels,uint32_t *hull,size_t capacity) {
    /* A convex envelope is used only to detect missing boundary evidence.
     * It never fills the mask or expands the displayed target rectangle. */
    size_t i,k=0,threshold;int64_t twice_area=0;uint32_t boundary=0,envelope;
    for(i=0;i<(size_t)w*h;i++)if(mask[i]) {
        while(k>=2 && turn(hull[k-2],hull[k-1],(uint32_t)i,w)<=0)k--;
        if(k>=capacity)return true;
        hull[k++]=(uint32_t)i;
    }
    if(k<2)return true;
    threshold=k+1;
    for(i=(size_t)w*h;i-->0;)if(mask[i]) {
        if(i==hull[k-1])continue;
        while(k>=threshold && turn(hull[k-2],hull[k-1],(uint32_t)i,w)<=0)k--;
        if(k>=capacity)return true;
        hull[k++]=(uint32_t)i;
    }
    if(k>1)k--;
    if(k<3)return true;
    for(i=0;i<k;i++) {
        uint32_t a=hull[i],b=hull[(i+1)%k];
        int32_t dx=(int32_t)(a%w)-(int32_t)(b%w),dy=(int32_t)(a/w)-(int32_t)(b/w);
        twice_area+=(int64_t)(a%w)*(b/w)-(int64_t)(b%w)*(a/w);
        boundary+=gcd_unsigned((unsigned)(dx<0?-dx:dx),(unsigned)(dy<0?-dy:dy));
    }
    if(twice_area<0)twice_area=-twice_area;
    /* Pick's theorem counts pixel centers inside/on the lattice envelope. */
    envelope=(uint32_t)((twice_area+boundary)/2)+1u;
    return envelope>pixels && (envelope-pixels)*100u>envelope*4u;
}
bool brown_detect(const uint8_t *rgb,unsigned w,unsigned h,bool swap,uint8_t *mask,
                  uint8_t *tmp,uint32_t *queue,size_t capacity,brown_result_t *result) {
    typedef struct {brown_box_t box;uint32_t seed;unsigned hue,saturation;} seed_t;
    seed_t seeds[BROWN_MAX_BOXES];unsigned seed_count=0;
    size_t i,count;uint32_t n;
    if(!rgb||!mask||!tmp||!queue||!result||w<3||h<3||w>320||h>240)return false;
    count=(size_t)w*h;
    if(count>capacity)return false;
    memset(result,0,sizeof *result);
    for(i=0;i<count;i++) {mask[i]=(uint8_t)is_seed(rgb+3*i,swap);if((i&1023u)==1023u)BROWN_YIELD();}
    clean_seed(mask,tmp,w,h);
    memcpy(tmp,mask,count);
    for(i=0;i<count;i++)if(tmp[i]) {
        brown_box_t box;seed_t candidate;unsigned insert=0,j,valid=0,hs=0,ss=0,strict=0;
        n=flood(tmp,w,h,(uint32_t)i,queue);box=measure(queue,n,w,h);
        if(n<24u||n*100u<count*BROWN_MIN_AREA_PERCENT||n*100u>count*55u||box.w<4u||box.h<5u||
           n*100u<(uint32_t)box.w*box.h*35u||(unsigned)box.w*100u<(unsigned)box.h*12u||box.w>(unsigned)box.h*6u)continue;
        for(j=0;j<n;j++)if(is_seed(rgb+3u*queue[j],swap)){int hh,s,v;hsv_at(rgb+3u*queue[j],swap,&hh,&s,&v);hs+=(unsigned)(hh>=174?0:hh);ss+=(unsigned)s;valid++;if(strict_seed(hh,s,v))strict++;}
        if(!valid)continue;
        if(strict*10u<n && ((unsigned)box.h*10u<box.w*13u ||
           n*100u<(uint32_t)box.w*box.h*65u || box.clipped_horizontal))continue;
        candidate.box=box;candidate.seed=(uint32_t)i;candidate.hue=hs/valid;candidate.saturation=ss/valid;
        while(insert<seed_count && seeds[insert].box.pixels>=n)insert++;
        if(insert>=BROWN_MAX_BOXES)continue;
        if(seed_count<BROWN_MAX_BOXES)seed_count++;
        for(j=seed_count-1u;j>insert;j--)seeds[j]=seeds[j-1u];
        seeds[insert]=candidate;
    }
    if(!seed_count){memset(mask,0,count);return true;}
    if(seed_count>1 && seeds[1].box.pixels*2u>=seeds[0].box.pixels) {
        unsigned j;result->count=seed_count;result->ambiguous=true;
        for(j=0;j<seed_count;j++){result->boxes[j]=seeds[j].box;result->boxes[j].incomplete=BROWN_INCOMPLETE_AMBIGUOUS;}
        memset(mask,0,count);return true;
    }
    {
        seed_t *seed=seeds;unsigned j;int hlow=(int)seed->hue-BROWN_SUPPORT_H_RADIUS,hhigh=(int)seed->hue+BROWN_SUPPORT_H_RADIUS;
        int slow=(int)seed->saturation-BROWN_SUPPORT_S_RADIUS,shigh=(int)seed->saturation+BROWN_SUPPORT_S_RADIUS;
        brown_box_t box;uint8_t reason=0;
        if(hlow<BROWN_SUPPORT_H_MIN)hlow=BROWN_SUPPORT_H_MIN;
        if(hhigh>BROWN_H_MAX+4)hhigh=BROWN_H_MAX+4;
        if(slow<18)slow=18;
        if(shigh>BROWN_SUPPORT_S_MAX)shigh=BROWN_SUPPORT_S_MAX;
        for(i=0;i<count;i++){int hh,s,v;hsv_at(rgb+3*i,swap,&hh,&s,&v);tmp[i]=(uint8_t)(mask[i]||(((hh>=hlow&&hh<=hhigh)||hh<=2||hh>=174)&&s>=slow&&s<=shigh&&v>=BROWN_SUPPORT_V_MIN));}
        n=flood(tmp,w,h,seed->seed,queue);box=measure(queue,n,w,h);
        const uint32_t grown_pixels=n;
        const bool initially_coherent=n*100u>=(uint32_t)box.w*box.h*65u ||
            seed->box.pixels*100u>=(uint32_t)seed->box.w*seed->box.h*65u;
        /* Trim narrow attachments before judging the region's rectangular
           fill. A hand attachment is exactly what can lower that fill. */
        {
            unsigned radius=w/80u;if(radius<1u)radius=1u;
            if(radius>(unsigned)box.w/6u)radius=(unsigned)box.w/6u;
            if(radius>(unsigned)box.h/6u)radius=(unsigned)box.h/6u;
            if(radius<1u)radius=1u;
            memset(mask,0,count);for(j=0;j<n;j++)mask[queue[j]]=1;
            coherent_region(mask,tmp,queue,w,h,radius);
            n=0;for(i=0;i<count;i++)if(mask[i])queue[n++]=(uint32_t)i;
            box=measure(queue,n,w,h);
        }
        /* A diffuse region must retain its observed mass: trimming fingers
           down to a small regular palm must not manufacture a target. */
        if(!initially_coherent && n*100u<grown_pixels*85u) {
            memset(mask,0,count);return true;
        }
        if(n*100u<(uint32_t)box.w*box.h*BROWN_MIN_FILL_PERCENT)reason|=BROWN_INCOMPLETE_SHAPE;
        /* The bright seed may cover only one side of a shaded trunk. Accept
         * larger growth only when the measured component itself is tall,
         * dense and has independently observed left/right boundary contrast.
         * Never enlarge a rectangle or join separated components. */
        box.horizontal_support=horizontal_support(rgb,mask,w,&box);
        const bool shaded_body=(unsigned)box.h*10u>=box.w*12u && !box.clipped_horizontal &&
            n*100u>=(uint32_t)box.w*box.h*85u && box.horizontal_support>=400u;
        if((n*2u>seed->box.pixels*5u && !shaded_body)||n*100u>count*55u)reason|=BROWN_INCOMPLETE_GROWTH;
        if(reason) {
            /* A coherent seed may still be shown as partial. Diffuse skin-like
             * regions are rejected instead of getting an invented full box. */
            if(seed->box.pixels*100u<(uint32_t)seed->box.w*seed->box.h*BROWN_MIN_FILL_PERCENT){memset(mask,0,count);return true;}
            for(i=0;i<count;i++)mask[i]=(uint8_t)is_seed(rgb+3*i,swap);
            clean_seed(mask,tmp,w,h);
            memcpy(tmp,mask,count);n=flood(tmp,w,h,seed->seed,queue);box=measure(queue,n,w,h);
        }
        memset(mask,0,count);for(j=0;j<n;j++)mask[queue[j]]=1;
        /* Fill only small enclosed texture/JPEG holes. Large holes remain
         * visible and make the contour unreliable; no occluded area is guessed. */
        for(i=0;i<count;i++)tmp[i]=(uint8_t)!mask[i];
        for(i=0;i<w;i++){if(tmp[i])(void)flood(tmp,w,h,(uint32_t)i,queue);if(tmp[(h-1u)*w+i])(void)flood(tmp,w,h,(uint32_t)((h-1u)*w+i),queue);}
        for(i=0;i<h;i++){if(tmp[i*w])(void)flood(tmp,w,h,(uint32_t)(i*w),queue);if(tmp[i*w+w-1u])(void)flood(tmp,w,h,(uint32_t)(i*w+w-1u),queue);}
        for(i=0;i<count;i++)if(tmp[i]) {
            uint32_t hole=flood(tmp,w,h,(uint32_t)i,queue);
            if(hole<=64u && hole*50u<=n){for(j=0;j<hole;j++)mask[queue[j]]=1;}
            else reason|=BROWN_INCOMPLETE_HOLE;
        }
        n=0;for(i=0;i<count;i++)if(mask[i])queue[n++]=(uint32_t)i;
        box=measure(queue,n,w,h);box.boundary_support=boundary_support(rgb,mask,w,h);
        if(box.clipped)reason|=BROWN_INCOMPLETE_EDGE;
        if(box.boundary_support<550u)reason|=BROWN_INCOMPLETE_CONTRAST;
        if(substantial_concavity(mask,w,h,n,queue,capacity))reason|=BROWN_INCOMPLETE_CONCAVITY;
        box.horizontal_support=horizontal_support(rgb,mask,w,&box);
        box.horizontal_reliable=!box.clipped_horizontal && !(reason&BROWN_INCOMPLETE_GROWTH) && box.horizontal_support>=250u;
        box.incomplete=reason;box.reliable=reason==0;result->boxes[0]=box;result->count=1;
    }
    return true;
}
static bool matching(const brown_box_t *a,const brown_box_t *b) {
    unsigned x0=a->x>b->x?a->x:b->x,y0=a->y>b->y?a->y:b->y;
    unsigned x1=(unsigned)a->x+a->w<(unsigned)b->x+b->w?(unsigned)a->x+a->w:(unsigned)b->x+b->w;
    unsigned y1=(unsigned)a->y+a->h<(unsigned)b->y+b->h?(unsigned)a->y+a->h:(unsigned)b->y+b->h;
    uint32_t overlap,total;
    if(x1<=x0||y1<=y0)return false;
    overlap=(x1-x0)*(y1-y0);total=(uint32_t)a->w*a->h+(uint32_t)b->w*b->h-overlap;
    return overlap*100u>=total*40u;
}
void brown_confirm(brown_confirmation_t *s,brown_result_t *r,unsigned camera,uint32_t sequence,uint32_t now) {
    brown_confirmation_t next;
    brown_result_t confirmed;
    bool used[BROWN_MAX_BOXES]={false};
    bool continuing,new_frame;
    unsigned i,j;
    if(!s||!r)return;
    if(r->ambiguous){memset(s,0,sizeof *s);return;}
    continuing=s->seen && s->camera==camera && (uint32_t)(now-s->at_ms)<=2000u;
    new_frame=!continuing || s->sequence!=sequence;
    memset(&next,0,sizeof next);memset(&confirmed,0,sizeof confirmed);
    next.camera=camera;next.sequence=sequence;next.at_ms=now;next.seen=true;
    next.count=r->count<BROWN_MAX_BOXES?r->count:BROWN_MAX_BOXES;
    for(i=0;i<next.count;i++) {
        next.boxes[i]=r->boxes[i];next.streak[i]=1;
        if(continuing)for(j=0;j<s->count && j<BROWN_MAX_BOXES;j++)if(!used[j] && matching(r->boxes+i,s->boxes+j)) {
            unsigned streak=s->streak[j]+(new_frame?1u:0u);
            next.streak[i]=(uint8_t)(streak>2u?2u:streak);used[j]=true;break;
        }
        if(next.streak[i]>=2u)confirmed.boxes[confirmed.count++]=r->boxes[i];
    }
    *s=next;*r=confirmed;
}
static void paint(uint8_t *rgb,unsigned w,unsigned h,unsigned x,unsigned y,uint8_t r,uint8_t g,uint8_t b) {
    uint8_t *p;
    if(x>=w||y>=h)return;
    p=rgb+3*((size_t)y*w+x);p[0]=r;p[1]=g;p[2]=b;
}
void brown_draw(uint8_t *rgb,unsigned w,unsigned h,const brown_result_t *result,const uint8_t *mask) {
    unsigned i,t,x,y;
    if(!rgb||!result||!mask||result->ambiguous||w<3||h<3||w>320||h>240)return;
    for(i=0;i<result->count && i<BROWN_MAX_BOXES;i++) {
        const brown_box_t *b=result->boxes+i;
        uint8_t r=(uint8_t)(b->reliable?0:255),g=(uint8_t)(b->reliable?255:0),blue=(uint8_t)(b->reliable?0:255);
        if(b->w<4||b->h<5||(unsigned)b->x+b->w>w||(unsigned)b->y+b->h>h)continue;
        for(y=1;y+1<h;y++)for(x=1;x+1<w;x++) {
            size_t at=(size_t)y*w+x;
            if(mask[at]&&(!mask[at-1]||!mask[at+1]||!mask[at-w]||!mask[at+w]))paint(rgb,w,h,x,y,r,g,blue);
        }
        /* Green rectangle means a detected target. Confidence remains in the
         * separate contour and telemetry; color must not change center logic. */
        r=0;g=255;blue=0;
        for(t=0;t<2;t++) {
            for(x=b->x;x<(unsigned)b->x+b->w;x++) {paint(rgb,w,h,x,b->y+t,r,g,blue);paint(rgb,w,h,x,b->y+b->h-1u-t,r,g,blue);}
            for(y=b->y;y<(unsigned)b->y+b->h;y++) {paint(rgb,w,h,b->x+t,y,r,g,blue);paint(rgb,w,h,b->x+b->w-1u-t,y,r,g,blue);}
        }
        x=b->x+b->w/2u;y=b->y+b->h/2u;
        /* White cross = bounding-box center. Magenta dot = mask centroid. */
        for(t=0;t<7;t++){paint(rgb,w,h,x-3u+t,y,255,255,255);paint(rgb,w,h,x,y-3u+t,255,255,255);}
        x=b->centroid_x_q8/256u;y=b->centroid_y_q8/256u;
        paint(rgb,w,h,x,y,255,0,255);
    }
}
