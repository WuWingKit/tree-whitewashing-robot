#ifndef TREE_BROWN_PROFILE_H
#define TREE_BROWN_PROFILE_H
/* Current camera2 sample block, corrected RGB, 2026-12-07.
 * Interior ROI x=36 y=36 w=89 h=36 in the rotated 160x120 reference.
 * OpenCV HSV: H in 0..179, S/V in 0..255. Includes initial interior
 * and moved-block frames: observed H 8..24, S 27..74, V 171..245;
 * margins below also cover decoder rounding and exposure changes.
 * This is a sample-color profile,
 * not a general tree-trunk classifier.
 * 2026-12-10 current upright block under brighter light: interior hue
 * 22..33, saturation 11..41. Pale seeds use a narrower yellow-brown hue
 * band (22..35), saturation >=12 and value >=170; ordinary brown seeds
 * retain saturation >=20. Neutral highlights are never seeds. */
#define BROWN_H_MIN 7
#define BROWN_H_MAX 35
#define BROWN_S_MIN 20
#define BROWN_S_MAX 90
#define BROWN_V_MIN 85
#define BROWN_V_MAX 255
#define BROWN_SEED_H_MIN 13
#define BROWN_PALE_H_MIN 22
#define BROWN_PALE_S_MIN 12
#define BROWN_PALE_S_MAX 60
#define BROWN_PALE_V_MIN 170
/* Same block in shade: H 9..14, S 20..30, V 114..130. Keep this
 * low-chroma branch below V=170 so it does not broaden bright skin seeds. */
#define BROWN_SHADE_H_MAX 18
#define BROWN_SHADE_S_MIN 18
#define BROWN_SHADE_S_MAX 40
#define BROWN_SHADE_V_MAX 170
#define BROWN_SUPPORT_V_MIN 50
#define BROWN_MIN_AREA_PERCENT 3u
#define BROWN_MIN_FILL_PERCENT 70u
#define BROWN_MIN_RELATIVE_PERCENT 15u
#define BROWN_PROFILE_ID "sample-block-20261210-v9"
#endif
