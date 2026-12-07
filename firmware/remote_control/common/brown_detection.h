#ifndef TREE_BROWN_DETECTION_H
#define TREE_BROWN_DETECTION_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define BROWN_MAX_BOXES 8u
enum { BROWN_INCOMPLETE_EDGE=1, BROWN_INCOMPLETE_SHAPE=2, BROWN_INCOMPLETE_GROWTH=4,
       BROWN_INCOMPLETE_HOLE=8, BROWN_INCOMPLETE_CONTRAST=16, BROWN_INCOMPLETE_AMBIGUOUS=32,
       BROWN_INCOMPLETE_CONCAVITY=64 };
typedef struct {
    uint16_t x,y,w,h;
    uint32_t pixels,centroid_x_q8,centroid_y_q8;
    uint16_t boundary_support;
    bool clipped,reliable;
    uint8_t incomplete;
    uint16_t horizontal_support;
    bool horizontal_reliable,clipped_horizontal,clipped_vertical;
    uint16_t left_support,right_support;
} brown_box_t;
typedef struct { unsigned count; brown_box_t boxes[BROWN_MAX_BOXES]; bool ambiguous; } brown_result_t;
typedef struct {
    uint32_t sequence,at_ms;
    unsigned camera,count;
    brown_box_t boxes[BROWN_MAX_BOXES];
    uint8_t streak[BROWN_MAX_BOXES];
    bool seen;
} brown_confirmation_t;
/* RGB pixels retain the camera JPEG's channel order. swap_rb matches the
 * existing cloud page's red/blue correction; drawing green is invariant. */
bool brown_detect(const uint8_t *rgb,unsigned width,unsigned height,bool swap_rb,
                  uint8_t *mask,uint8_t *temporary,uint32_t *queue,size_t capacity,
                  brown_result_t *result);
/* mask is returned as the selected object's visible segmentation, not all brown pixels. */
void brown_draw(uint8_t *rgb,unsigned width,unsigned height,const brown_result_t *result,const uint8_t *mask);
/* No frame queue: only matching detections on two fresh images are drawn. */
void brown_confirm(brown_confirmation_t *state,brown_result_t *result,
                   unsigned camera,uint32_t sequence,uint32_t now_ms);
#ifdef __cplusplus
}
#endif
#endif
