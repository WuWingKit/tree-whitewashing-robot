#include "camera_image.h"
#include <string.h>

bool camera_image_tile_180(uint8_t *dst, unsigned width, unsigned height,
                           const uint8_t *src, unsigned left, unsigned top,
                           unsigned right, unsigned bottom) {
    if(!dst || !src || width>320u || height>240u || left>right || top>bottom ||
       right>=width || bottom>=height) return false;
    for(unsigned y=top;y<=bottom;y++) {
        size_t end=((size_t)(height-y)*width-left)*3u;
        for(unsigned x=left;x<=right;x++) {
            end-=3u;
            memcpy(dst+end,src,3u);
            src+=3u;
        }
    }
    return true;
}

static unsigned difference(unsigned a, unsigned b) { return a > b ? a-b : b-a; }
static unsigned maximum(const uint8_t *p) {
    unsigned v=p[0]>p[1]?p[0]:p[1]; return v>p[2]?v:p[2];
}
static unsigned distance_rgb(const uint8_t *a, const uint8_t *b) {
    unsigned v=difference(a[0],b[0]), d=difference(a[1],b[1]);
    if(d>v)v=d;
    d=difference(a[2],b[2]); return d>v?d:v;
}
static uint16_t permille(uint32_t count, size_t total) {
    return (uint16_t)(((uint64_t)count*1000u+total/2u)/total);
}

bool camera_image_prepare_sliced(uint8_t *rgb, unsigned width, unsigned height,
                          uint8_t *scratch, size_t scratch_bytes,
                          camera_image_stats_t *stats,
                          void (*yield_fn)(void *), void *context) {
    size_t count, bytes;
    uint32_t white=0, clipped=0, changed=0, highlights=0;
    uint64_t sum_level=0;
    camera_image_stats_t measured={0};
    if(stats)*stats=measured;
    if(!rgb || !scratch || !width || !height || width>640u || height>480u)return false;
    count=(size_t)width*height; bytes=3u*count;
    if(scratch_bytes<bytes)return false;
    /* Reject aliasing before touching either buffer. uintptr_t avoids comparing
       unrelated pointers with undefined C relational-pointer semantics. */
    if((uintptr_t)rgb<=(uintptr_t)scratch ?
       (uintptr_t)scratch-(uintptr_t)rgb<bytes :
       (uintptr_t)rgb-(uintptr_t)scratch<bytes)return false;
    memcpy(scratch,rgb,bytes);
    for(unsigned y=0;y<height;y++) {
      for(unsigned x=0;x<width;x++) {
        const size_t index=(size_t)y*width+x;
        const uint8_t *p=scratch+3u*index;
        uint8_t *out=rgb+3u*index;
        const unsigned source_max=maximum(p);
        if(p[0]>=250 && p[1]>=250 && p[2]>=250)white++;
        if(source_max>=250)clipped++;
        /* Mean is symmetric to the existing camera R/B correction. It is an
           exposure diagnostic, not photometric luminance or a sensor reading. */
        sum_level+=(p[0]+p[1]+p[2]+1u)/3u;
        if(x && y && x+1u<width && y+1u<height) {
            unsigned lo[3]={255,255,255}, hi[3]={0,0,0}, neighbors[3]={0,0,0};
            unsigned sums[3]={p[0]*16u,p[1]*16u,p[2]*16u}, weight=16u;
            for(int dy=-1;dy<=1;dy++)for(int dx=-1;dx<=1;dx++) {
                const uint8_t *q;
                unsigned delta, range, spatial, w;
                if(!dx && !dy)continue;
                q=scratch+3u*((size_t)((int)y+dy)*width+(unsigned)((int)x+dx));
                for(unsigned c=0;c<3;c++) {
                    if(q[c]<lo[c])lo[c]=q[c];
                    if(q[c]>hi[c])hi[c]=q[c];
                    neighbors[c]+=q[c];
                }
                delta=distance_rgb(p,q);
                range=delta<=12u?4u:delta<=24u?2u:delta<=36u?1u:0u;
                spatial=dx && dy?1u:2u; w=range*spatial;
                weight+=w;
                for(unsigned c=0;c<3;c++)sums[c]+=w*q[c];
            }
            /* Remove only a neutral isolated bright/dark impulse surrounded
               on ALL eight sides by a coherent neighborhood. Real edges,
               thin lines and colored dots are not treated as white noise. */
            bool flat=true, bright=true, dark=true;
            for(unsigned c=0;c<3;c++) {
                if(hi[c]-lo[c]>32u)flat=false;
                if((unsigned)p[c]<hi[c]+33u)bright=false;
                if((unsigned)p[c]+33u>lo[c])dark=false;
            }
            for(unsigned c=0;c<3;c++)out[c]=(uint8_t)(flat && (bright||dark)?
                (neighbors[c]+4u)/8u : (sums[c]+weight/2u)/weight);
        }
        if(distance_rgb(p,out)>=2u)changed++;
        /* A gentle highlight shoulder: leave all values <=200 alone; map
           255 to 239 with a monotonic curve. Common channel scaling preserves
           hue; it reduces glare, CANNOT reconstruct clipped source detail.
           Detection uses the original source, so display tone does not alter
           the calibrated HSV classifier or center decisions. */
        const unsigned v=maximum(out);
        if(v>200u) {
            const unsigned d=v-200u, mapped=v-(d*d*16u+1512u)/3025u;
            for(unsigned c=0;c<3;c++)out[c]=(uint8_t)((out[c]*mapped+v/2u)/v);
            highlights++;
        }
      }
      if(yield_fn && (y+1u)%8u==0u)yield_fn(context);
    }
    measured.white_clip_permille=permille(white,count);
    measured.channel_clip_permille=permille(clipped,count);
    measured.denoised_permille=permille(changed,count);
    measured.highlight_permille=permille(highlights,count);
    measured.mean_level=(uint8_t)((sum_level+count/2u)/count);
    if(stats)*stats=measured;
    return true;
}
bool camera_image_prepare(uint8_t *rgb, unsigned width, unsigned height,
                          uint8_t *scratch, size_t scratch_bytes,
                          camera_image_stats_t *stats) {
    return camera_image_prepare_sliced(rgb,width,height,scratch,scratch_bytes,stats,NULL,NULL);
}
