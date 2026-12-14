#include "brown_detection.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define W 160u
#define H 120u
static uint8_t rgb[W*H*3u],mask[W*H],temporary[W*H];
static uint32_t queue[W*H];
static void background(void) {memset(rgb,25,sizeof rgb);}
static void rectangle(unsigned x,unsigned y,unsigned w,unsigned h,uint8_t r,uint8_t g,uint8_t b) {
    unsigned xx,yy;
    for(yy=y;yy<y+h;yy++)for(xx=x;xx<x+w;xx++) {
        uint8_t *p=rgb+3u*(yy*W+xx);p[0]=r;p[1]=g;p[2]=b;
    }
}
static brown_result_t run(bool swap) {
    brown_result_t result;
    assert(brown_detect(rgb,W,H,swap,mask,temporary,queue,W*H,&result));
    return result;
}
int main(void) {
    brown_result_t result;unsigned i;
    const uint8_t negatives[][3]={{220,20,20},{25,180,25},{20,20,220},{220,220,220},{10,10,10},{255,145,0},{30,40,75},{213,204,185},{225,175,155}};
    background();rectangle(45,10,30,100,105,146,201);
    result=run(true);assert(result.count==1 && result.boxes[0].x==45 && result.boxes[0].y==10);
    assert(result.boxes[0].w==30 && result.boxes[0].h==100 && !result.boxes[0].clipped);
    assert(run(false).count==0);
    assert(result.boxes[0].reliable);
    result=run(true); /* Drawing must use the mask from the same observation. */
    brown_draw(rgb,W,H,&result,mask);assert(rgb[3u*(10u*W+45u)+1u]==255);
    assert(rgb[0]==25 && rgb[1]==25 && rgb[2]==25);
    for(i=0;i<sizeof negatives/sizeof negatives[0];i++) {
        background();rectangle(45,10,30,100,negatives[i][0],negatives[i][1],negatives[i][2]);
        assert(run(false).count==0);
    }
    rectangle(0,0,W,H,201,146,105);assert(run(false).count==0);
    background();rectangle(0,10,30,100,201,146,105);result=run(false);assert(result.count==1 && !result.boxes[0].reliable && result.boxes[0].clipped);
    assert(!result.boxes[0].horizontal_reliable && result.boxes[0].clipped_horizontal);
    background();rectangle(60,0,40,H,201,146,105);result=run(false);
    assert(result.count==1 && !result.boxes[0].reliable && result.boxes[0].clipped_vertical && !result.boxes[0].clipped_horizontal);
    assert(result.boxes[0].horizontal_reliable && result.boxes[0].x==60 && result.boxes[0].w==40);
    background();rectangle(60,40,1,1,201,146,105);assert(run(false).count==0);
    background();rectangle(20,20,25,80,201,146,105);rectangle(110,20,25,80,201,146,105);
    assert(run(false).count==2);
    background();rectangle(5,10,110,60,201,146,105);rectangle(120,80,35,20,201,146,105);
    assert(run(false).count==1);
    background();rectangle(80,40,12,8,201,146,105);assert(run(false).count==0);
    background();rectangle(100,30,6,40,201,146,105);rectangle(106,64,16,6,201,146,105);
    assert(run(false).count==0);
    background();
    for(i=0;i<12;i++)rectangle(5u+(i%4u)*38u,5u+(i/4u)*37u,30,20,201,146,105);
    assert(run(false).count==BROWN_MAX_BOXES);
    assert(!brown_detect(rgb,W,H,false,mask,temporary,queue,W*H-1u,&result));
    assert(!brown_detect(rgb,321,H,false,mask,temporary,queue,W*H,&result));
    /* A darker connected half belongs to the same visible object. A separate
     * brown item must not be joined into its bounding box. */
    background();rectangle(20,30,50,60,105,146,201);rectangle(70,30,60,60,52,73,100);
    rectangle(135,30,20,30,105,146,201);result=run(true);
    assert(result.count==1 && result.boxes[0].x==20 && result.boxes[0].w==110 && result.boxes[0].reliable);
    /* An attached thin colored fragment is not the dominant object's body. */
    background();rectangle(30,30,80,60,105,146,201);rectangle(110,32,40,4,105,146,201);result=run(true);
    assert(result.count==1 && result.boxes[0].x==30 && result.boxes[0].w==80);
    /* Large occlusion is retained, flagged, and separates the mask centroid
     * from the center of the visible bounding rectangle. */
    background();rectangle(35,20,80,80,105,146,201);rectangle(40,25,10,20,255,255,255);result=run(true);
    assert(result.count==1 && !result.boxes[0].reliable && (result.boxes[0].incomplete&BROWN_INCOMPLETE_HOLE));
    assert(!mask[30u*W+45u]);assert(result.boxes[0].centroid_x_q8>75u*256u);
    background();rectangle(35,20,80,80,105,146,201);rectangle(60,40,3,3,255,255,255);result=run(true);
    assert(result.count==1 && mask[41u*W+61u]);
    background();rectangle(35,20,80,80,105,146,201);rectangle(95,55,20,25,255,255,255);result=run(true);
    assert(result.count==1 && !result.boxes[0].reliable && (result.boxes[0].incomplete&BROWN_INCOMPLETE_CONCAVITY));
    assert(!mask[65u*W+105u]); /* An external occlusion is never invented. */
    {
        brown_confirmation_t confirmation={0};brown_result_t original,checked;
        background();rectangle(45,10,30,100,105,146,201);original=run(true);assert(original.count==1);
        checked=original;brown_confirm(&confirmation,&checked,1,1,100);assert(checked.count==0);
        checked=original;brown_confirm(&confirmation,&checked,1,1,150);assert(checked.count==0);
        checked=original;brown_confirm(&confirmation,&checked,1,2,200);assert(checked.count==1);
        memset(&checked,0,sizeof checked);brown_confirm(&confirmation,&checked,1,3,300);assert(checked.count==0);
        checked=original;brown_confirm(&confirmation,&checked,1,4,400);assert(checked.count==0);
        checked=original;brown_confirm(&confirmation,&checked,1,5,500);assert(checked.count==1);
        checked=original;brown_confirm(&confirmation,&checked,0,6,600);assert(checked.count==0);
        checked=original;brown_confirm(&confirmation,&checked,0,7,3000);assert(checked.count==0);
    }
    /* One physical upright face with red-wrap shadows and a brighter right
     * side must form one contour, not a box around the bright patch. */
    background();rectangle(55,0,20,H,67,50,51);rectangle(75,0,20,H,72,58,56);rectangle(95,0,20,H,110,80,65);
    result=run(false);assert(result.count==1 && result.boxes[0].x==55 && result.boxes[0].w==60);
    assert(result.boxes[0].horizontal_reliable && result.boxes[0].clipped_vertical);
    background();rectangle(45,10,30,100,70,51,36);result=run(false);
    assert(result.count==1 && result.boxes[0].w==30 && result.boxes[0].h==100);
    background();rectangle(45,10,30,100,50,36,26);result=run(false);assert(result.count==1);
    background();rectangle(30,45,70,40,100,75,66);rectangle(35,15,6,30,100,75,66);rectangle(55,10,6,35,100,75,66);
    assert(run(false).count==0); /* Dim diffuse palm/fingers shape, not a dense vertical body. */
    background();rectangle(45,10,30,100,60,60,60);assert(run(false).count==0);
    background();rectangle(45,10,30,100,30,35,45);assert(run(false).count==0);
    puts("PASS actual C brown detector: color correction, boxes, negative colors, full view, clipping, noise, multiple regions, bounded memory and drawing");
    return 0;
}
