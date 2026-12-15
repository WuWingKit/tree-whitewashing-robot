#include "camera_image.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { W=64, H=48, N=W*H, BYTES=N*3 };
static uint8_t rgb[BYTES], original[BYTES], scratch[BYTES+2];
static camera_image_stats_t stats;
static unsigned yields;
static void count_yield(void *context) { ++*(unsigned*)context; }
static uint32_t random_state=17;
static unsigned random_value(void) {
    random_state=random_state*1664525u+1013904223u; return random_state>>16;
}
static void prepare(void) {
    scratch[0]=23;scratch[BYTES+1]=57;
    assert(camera_image_prepare(rgb,W,H,scratch+1,BYTES,&stats));
    assert(scratch[0]==23 && scratch[BYTES+1]==57);
}
static void rotated_tiles(void) {
    /* Two adjacent tiles and a partial bottom row on an odd-sized frame. */
    uint8_t source[45], dest[47]={0};
    for(unsigned k=0;k<sizeof source;k++)source[k]=(uint8_t)(k+1u);
    assert(camera_image_tile_180(dest+1,5,3,source,0,0,2,1));
    assert(camera_image_tile_180(dest+1,5,3,source+18,3,0,4,1));
    assert(camera_image_tile_180(dest+1,5,3,source+30,0,2,4,2));
    const uint8_t order[]={14,13,12,11,10,9,8,5,4,3,7,6,2,1,0};
    for(unsigned i=0;i<15u;i++)assert(!memcmp(dest+1+3*i,source+3*order[i],3));
    assert(!camera_image_tile_180(dest+1,5,3,source,3,0,5,0));
    assert(!camera_image_tile_180(dest+1,5,3,source,0,2,2,1));
    assert(dest[0]==0 && dest[46]==0);
    /* Verify a second half-turn restores every channel at a real frame size. */
    static uint8_t frame[160*120*3], turned[sizeof frame], restored[sizeof frame];
    for(unsigned i=0;i<sizeof frame;i++)frame[i]=(uint8_t)(i*13u);
    assert(camera_image_tile_180(turned,160,120,frame,0,0,159,119));
    assert(!memcmp(turned,frame+sizeof frame-3,3));
    assert(camera_image_tile_180(restored,160,120,turned,0,0,159,119));
    assert(!memcmp(restored,frame,sizeof frame));
}
int main(void) {
    rotated_tiles();
    memset(rgb,127,sizeof rgb);memcpy(original,rgb,sizeof rgb);
    assert(!camera_image_prepare(rgb,W,H,scratch,BYTES-1,&stats));
    assert(!memcmp(rgb,original,sizeof rgb));
    assert(!camera_image_prepare(rgb,W,H,rgb,BYTES,&stats));
    assert(!camera_image_prepare(rgb,W,H,rgb+1,BYTES,&stats));
    assert(!memcmp(rgb,original,sizeof rgb));
    assert(!camera_image_prepare(rgb,0,H,scratch,BYTES,&stats));
    assert(!camera_image_prepare(rgb,641,1,scratch,BYTES,&stats));
    prepare();assert(!memcmp(rgb,original,sizeof rgb));
    assert(!stats.white_clip_permille && !stats.channel_clip_permille && stats.mean_level==127);

    /* Spatial reduction of seeded flat-field noise, without frame averaging. */
    for(unsigned i=0;i<BYTES;i++)rgb[i]=(uint8_t)(120+(int)(random_value()%21)-10);
    memcpy(original,rgb,sizeof rgb);prepare();
    uint64_t before=0,after=0;
    for(unsigned y=1;y<H-1;y++)for(unsigned x=1;x<W-1;x++)for(unsigned c=0;c<3;c++) {
        unsigned i=3*(y*W+x)+c;
        int a=(int)original[i]-120,b=(int)rgb[i]-120;
        before+=(unsigned)(a*a);after+=(unsigned)(b*b);
    }
    assert(after*100u<before*65u);
    assert(stats.denoised_permille>500u);

    /* Step boundaries and one-pixel structure must not bleed or disappear. */
    for(unsigned y=0;y<H;y++)for(unsigned x=0;x<W;x++)
        for(unsigned c=0;c<3;c++)rgb[3*(y*W+x)+c]=(uint8_t)(x<W/2?35:175);
    memcpy(original,rgb,sizeof rgb);prepare();assert(!memcmp(rgb,original,sizeof rgb));
    memset(rgb,90,sizeof rgb);
    for(unsigned y=0;y<H;y++)memset(rgb+3*(y*W+W/2),180,3);
    memcpy(original,rgb,sizeof rgb);prepare();assert(!memcmp(rgb,original,sizeof rgb));

    /* Isolated neutral impulse removed; a colored feature survives. */
    memset(rgb,120,sizeof rgb);memset(rgb+3*(W*20+20),255,3);prepare();
    assert(rgb[3*(W*20+20)]==120);
    memset(rgb,120,sizeof rgb);rgb[3*(W*20+20)]=190;prepare();
    assert(rgb[3*(W*20+20)]==190 && rgb[3*(W*20+20)+1]==120);

    /* No fake recovery of blown highlights: source clipping remains reported. */
    memset(rgb,255,sizeof rgb);prepare();
    assert(stats.white_clip_permille==1000 && stats.channel_clip_permille==1000);
    assert(stats.highlight_permille==1000 && stats.mean_level==255);
    for(unsigned i=0;i<BYTES;i++)assert(rgb[i]==239);
    uint8_t ramp[256*3],temp[sizeof ramp];
    for(unsigned i=0;i<256;i++)memset(ramp+3*i,(int)i,3);
    assert(camera_image_prepare(ramp,256,1,temp,sizeof temp,&stats));
    for(unsigned i=1;i<256;i++)assert(ramp[3*i]>=ramp[3*(i-1)]);
    for(unsigned i=0;i<=200;i++)assert(ramp[3*i]==i);

    /* Camera channel swap and display filter commute. */
    for(unsigned i=0;i<N;i++) {rgb[3*i]=90;rgb[3*i+1]=180;rgb[3*i+2]=240;}
    prepare();
    const uint8_t a=rgb[0],b=rgb[1],c=rgb[2];
    for(unsigned i=0;i<N;i++) {rgb[3*i]=240;rgb[3*i+1]=180;rgb[3*i+2]=90;}
    prepare();assert(rgb[0]==c && rgb[1]==b && rgb[2]==a);
    /* Cooperative scheduling must not alter pixels or diagnostics, and invalid
       input must not call into the scheduler. */
    for(unsigned i=0;i<BYTES;i++)rgb[i]=(uint8_t)random_value();
    memcpy(original,rgb,sizeof rgb);prepare();
    uint8_t expected[BYTES];memcpy(expected,rgb,sizeof rgb);
    camera_image_stats_t expected_stats=stats;
    memcpy(rgb,original,sizeof rgb);yields=0;
    assert(!camera_image_prepare_sliced(rgb,W,H,scratch,BYTES-1,&stats,count_yield,&yields));
    assert(yields==0);
    assert(camera_image_prepare_sliced(rgb,W,H,scratch,BYTES,&stats,count_yield,&yields));
    assert(yields==H/8u && !memcmp(rgb,expected,sizeof rgb));
    assert(!memcmp(&stats,&expected_stats,sizeof stats));
    puts("PASS image: bounded scratch, seeded noise, edges, impulses, highlight monotonicity and RGB/BGR symmetry");
    return 0;
}
