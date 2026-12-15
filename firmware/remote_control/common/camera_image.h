#ifndef TREE_CAMERA_IMAGE_H
#define TREE_CAMERA_IMAGE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#define CAMERA_IMAGE_PROFILE "edge-denoise-highlight-v1"
#define CAMERA_IMAGE_JPEG_QUALITY 93

/* Place an RGB888 decoder tile at its half-turn position. The source is
 * tightly packed (including partial edge tiles); destination is width*height.
 * Rotation keeps RGB channels together, independent of display R/B correction. */
bool camera_image_tile_180(uint8_t *dst, unsigned width, unsigned height,
                           const uint8_t *src, unsigned left, unsigned top,
                           unsigned right, unsigned bottom);
typedef struct {
    uint16_t white_clip_permille, channel_clip_permille;
    uint16_t denoised_permille, highlight_permille;
    uint8_t mean_level;
} camera_image_stats_t;

/* Display processing only: call AFTER detection and BEFORE drawing overlays.
 * One 3x3 spatial pass, no history/queued frames, no sharpening or upscaling.
 * RGB/BGR symmetric. Measurements refer to the unprocessed decoded source.
 * scratch must be a separate buffer of at least width*height*3 bytes.
 * Failure leaves rgb unchanged. No allocation; scratch can reuse a finished
 * detector queue, whose capacity is width*height*sizeof(uint32_t).
 */
bool camera_image_prepare(uint8_t *rgb, unsigned width, unsigned height,
                          uint8_t *scratch, size_t scratch_bytes,
                          camera_image_stats_t *stats);
/* Same pixels and validation as prepare; an optional callback after each
 * eight rows lets an embedded caller give communication tasks CPU time.
 * Callback must not modify the image or scratch buffers. */
bool camera_image_prepare_sliced(uint8_t *rgb, unsigned width, unsigned height,
                          uint8_t *scratch, size_t scratch_bytes,
                          camera_image_stats_t *stats,
                          void (*yield_fn)(void *), void *context);
#ifdef __cplusplus
}
#endif
#endif
