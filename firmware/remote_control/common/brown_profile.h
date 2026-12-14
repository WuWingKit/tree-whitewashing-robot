#ifndef TREE_BROWN_PROFILE_H
#define TREE_BROWN_PROFILE_H
/* User's replacement vertical wooden-brown block, work camera, 2026-12-14.
 * RGB corrected exactly as 0.7.48 display. Stable interior ROI (66,15,11,90)
 * in rotated 160x120 frames: H about 10..14, S about 99..138, V 173..237.
 * Earlier exposure-settling frame: H 14..24, S 89..131. Clipped/neutral
 * startup highlights are deliberately not seeds. This is sample-color
 * segmentation, not semantic identification of arbitrary trunks or hands.
 * 2026-12-14 shadowed full-face observation: seed color remains strict,
 * but only the seed-connected object's support permits darker/desaturated
 * pixels. Growth must retain coherent geometry and observed side edges.
 * HSV H 0..179, S/V 0..255. Image samples remain private outside Git.
 */
#define BROWN_H_MIN 8
#define BROWN_H_MAX 25
#define BROWN_S_MIN 80
#define BROWN_S_MAX 180
#define BROWN_V_MIN 75
#define BROWN_V_MAX 255
#define BROWN_SEED_H_MIN 9
#define BROWN_SUPPORT_H_MIN 2
#define BROWN_SUPPORT_H_RADIUS 12
#define BROWN_SUPPORT_S_RADIUS 75
#define BROWN_SUPPORT_S_MAX 210
#define BROWN_SUPPORT_V_MIN 25
#define BROWN_MIN_AREA_PERCENT 3u
#define BROWN_MIN_FILL_PERCENT 70u
#define BROWN_MIN_RELATIVE_PERCENT 15u
#define BROWN_PROFILE_ID "wood-block-shadow-20261214-v2"
#endif
