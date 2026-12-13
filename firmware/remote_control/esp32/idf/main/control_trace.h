#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum control_stage { CONTROL_IDLE, CONTROL_STOP, CONTROL_ARM, CONTROL_WAIT, CONTROL_READY, CONTROL_RELAY };
typedef struct {
    uint32_t magic, stage, pc, cpu, count, addresses[10];
} control_trace_t;
extern volatile control_trace_t control_trace;
extern control_trace_t previous_control;
void control_trace_init(void);
#ifdef __cplusplus
}
#endif
