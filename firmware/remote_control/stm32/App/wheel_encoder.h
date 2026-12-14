#ifndef WHEEL_ENCODER_H
#define WHEEL_ENCODER_H
#include <stdint.h>

void wheel_encoder_init(void);
int32_t wheel_last_edges(unsigned wheel);
uint8_t wheel_encoder_sample(int16_t cps[4],uint32_t elapsed);
#endif
