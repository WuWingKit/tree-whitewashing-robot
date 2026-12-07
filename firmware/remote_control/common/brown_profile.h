#ifndef TREE_BROWN_PROFILE_H
#define TREE_BROWN_PROFILE_H
/* Current camera2 sample block, corrected RGB, 2026-12-07.
 * Interior ROI x=36 y=36 w=89 h=36 in the rotated 160x120 reference.
 * OpenCV HSV: H in 0..179, S/V in 0..255. Includes initial interior
 * and moved-block frames: observed H 8..24, S 27..74, V 171..245;
 * margins below also cover decoder rounding and exposure changes.
 * This is a sample-color profile,
 * not a general tree-trunk classifier. */
#define BROWN_H_MIN 7
#define BROWN_H_MAX 28
#define BROWN_S_MIN 20
#define BROWN_S_MAX 90
#define BROWN_V_MIN 85
#define BROWN_V_MAX 255
#define BROWN_SEED_H_MIN 13
#define BROWN_SUPPORT_V_MIN 50
#define BROWN_MIN_AREA_PERCENT 3u
#define BROWN_MIN_FILL_PERCENT 70u
#define BROWN_MIN_RELATIVE_PERCENT 15u
#define BROWN_PROFILE_ID "sample-block-20261207-v4"
#endif
