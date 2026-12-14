#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "camera_image.h"
#include "src/rc_visual_center.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    uint32_t processed,annotated,decode_errors,encode_errors,allocation_errors;
    uint32_t last_frame,last_at_ms,source_at_ms,process_ms;
    uint32_t display_encoded;
    uint16_t source_width,source_height;
    camera_image_stats_t image;
    bool image_prepared,detection_valid;
    uint16_t width,height,x,y,w,h;
    uint32_t centroid_x_q8,centroid_y_q8;
    uint16_t boundary_support;
    uint8_t camera,candidates;
    bool reliable,ambiguous;
    uint8_t incomplete;
    uint16_t horizontal_support;
    bool horizontal_reliable,clipped_horizontal,clipped_vertical;
    rc_visual_center_t center;
} brown_vision_stats_t;
/* Runs only in the independent local vision task. Failure preserves the original JPEG. */
bool brown_vision_annotate(uint8_t *jpeg,size_t *length,size_t capacity,unsigned slot,uint32_t sequence,uint32_t source_age_ms);
void brown_vision_stats(brown_vision_stats_t *out);
/* Independent local vision worker. The cloud uploader only copies its cache. */
bool brown_vision_start(void);
void brown_vision_select(unsigned camera);
size_t brown_vision_copy(unsigned slot,uint8_t *jpeg,size_t capacity,uint32_t *sequence);
size_t brown_vision_copy_with_age(unsigned slot,uint8_t *jpeg,size_t capacity,uint32_t *sequence,uint32_t *age_ms);
bool brown_vision_selected(unsigned slot);
#ifdef __cplusplus
}
#endif
