#ifndef RC_VISUAL_CENTER_H
#define RC_VISUAL_CENTER_H
#include "brown_detection.h"
#ifdef __cplusplus
extern "C" {
#endif
#define RC_VISUAL_CENTER_BAND_PERMILLE 30u
#define RC_VISUAL_CENTER_FRAMES 2u
/* The fixed reference is always the geometric image midpoint (50% width).
 * It does not depend on the detected target's present location. */
#define RC_VISUAL_CENTER_REFERENCE_BP 5000u
/* The worker consumes latest images at about 3 fps. */
#define RC_VISUAL_CENTER_FRESH_MS 500u
#define RC_VISUAL_CENTER_GAP_MS 750u
typedef struct {
    uint32_t sequence,at_ms;
    unsigned width,height;
    brown_box_t box;
    int16_t error_permille;
    uint8_t streak;
    bool seen,valid,exact,direction_only;
    int8_t direction_sign;
} rc_visual_center_t;
/* Camera 2 only. The reported horizontal sign follows the console's 180-degree
 * display rotation. This observer never commands motors or other outputs. */
void rc_visual_center_observe(rc_visual_center_t *state,const brown_result_t *result,
                             unsigned width,unsigned height,unsigned camera,
                             uint32_t sequence,uint32_t now_ms);
unsigned rc_visual_reference_x2(unsigned width);
bool rc_visual_center_fresh(const rc_visual_center_t *state,uint32_t now_ms);
bool rc_visual_centered(const rc_visual_center_t *state,uint32_t now_ms);
#ifdef __cplusplus
}
#endif
#endif
