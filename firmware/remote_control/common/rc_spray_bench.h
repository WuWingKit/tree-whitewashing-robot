#ifndef RC_SPRAY_BENCH_H
#define RC_SPRAY_BENCH_H

#include <stdbool.h>
#include "rc_protocol.h"

#define RC_SPRAY_MCU_TIMEOUT_MS 400u
#define RC_SPRAY_JOG_MAX 256
#define RC_LIMIT_RELEASE_PULSES 7200
#define RC_SPRAY_DEFAULT_JOG_HZ 800
#define RC_SPRAY_MIN_HZ 200
#define RC_SPRAY_MAX_HZ 7200
#define RC_SPRAY_JOG_MAX_HZ 3600
#define RC_SPRAY_MAX_POSITION 300000L

typedef enum {
    SPRAY_OFF, SPRAY_CALIBRATE, SPRAY_OPEN_FIRST, SPRAY_GO_LOW,
    SPRAY_CLOSE, SPRAY_ASCEND, SPRAY_OPEN_TOP, SPRAY_RETURN, SPRAY_DONE, SPRAY_FAULT,
    SPRAY_SEEK_LOW, SPRAY_RELEASE_LOW, SPRAY_SEEK_HIGH, SPRAY_HOME_LOW
} spray_state_t;

typedef enum { SPRAY_SLIDE_IDLE, SPRAY_SLIDE_RUNNING, SPRAY_SLIDE_FAILED, SPRAY_SLIDE_LIMIT } spray_slide_t;

typedef struct {
    int32_t travel;
    uint16_t opened, closed;
    bool up_a;
    uint8_t work_percent; /* zero is a legacy profile: 100% */
    uint16_t release_pulses; /* measured clearance of the NC lower switch */
} spray_profile_t;

typedef struct {
    bool (*slide_start)(bool direction_a, uint16_t pulses, uint16_t hz);
    spray_slide_t (*slide_status)(void);
    bool (*servo_send)(uint16_t position, uint32_t now);
    bool (*servo_busy)(void);
    void (*shutdown)(void);
    bool (*save)(const spray_profile_t *profile);
    uint16_t (*limits)(void); /* NULL: legacy board without limit capability */
    uint16_t (*slide_completed)(void); /* actual emitted rising edges in last burst */
} spray_outputs_t;

typedef struct {
    spray_state_t state;
    uint32_t lease_at, servo_at, slide_at, cycle_end;
    spray_profile_t stored;
    int32_t position, high;
    int16_t slide_delta, hold_arg;
    uint16_t servo, opened, closed, hz, jog_hz, run_hz;
    uint16_t last_command, heartbeat_seq;
    uint8_t result, reason, hold_mode;
    uint8_t work_percent;
    int32_t seek_pulses, measured;
    uint16_t release_pulses, pending_release;
    uint32_t seek_end;
    bool low_set, up_a, servo_pending, servo_known, wet, pump;
} spray_bench_t;

void spray_stop(spray_bench_t *bench, const spray_outputs_t *io, spray_stop_reason_t reason);
bool spray_calibrating(const spray_bench_t *bench);
void spray_guard(spray_bench_t *bench, const spray_outputs_t *io, bool estop, uint32_t now);
void spray_command(spray_bench_t *bench, const spray_outputs_t *io,
                   const rc_frame_t *command, uint16_t servo, uint32_t now);
void spray_tick(spray_bench_t *bench, const spray_outputs_t *io, bool estop, uint32_t now);
bool spray_ready(const spray_bench_t *bench);
bool spray_saved(const spray_bench_t *bench);
bool spray_slide_saved(const spray_bench_t *bench);
bool spray_homing(const spray_bench_t *bench);
int32_t spray_work_end(const spray_bench_t *bench);

#endif
