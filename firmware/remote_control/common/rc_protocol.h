#ifndef RC_PROTOCOL_H
#define RC_PROTOCOL_H
#include <stdint.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
#define RC_FRAME_SIZE 12u
#define RC_VERSION 1u
#define RC_MAX_DUTY 600 /* PWM permille, MD04 rated-use recommendation */
#define RC_LEGACY_MAX_DUTY 350
/* ToF frames carry millimeters. Maximum is the encoding bound, not an optical specification. */
#define RC_TOF_MM_PER_COUNT 3
#define RC_TOF_MIN_MM 20
#define RC_TOF_MAX_REPORTED_MM (255 * RC_TOF_MM_PER_COUNT)
/* RC_TREE_DRY/WET arg: ticks per 100 mm [0:10], speed index [11:12],
 * bit 13 = front approach. RC_TREE_FRAME seq = live link, right = image
 * sequence modulo 65536. Left is the display offset in permille. Add
 * 2000 for front camera. 998/2998 = decoded empty work/front view,
 * -498 = work entering left, 997 = expired observation, 999 = unavailable/ambiguous (both cameras).
 * RC_STATUS_TREE: seq=sum of 4 signed wheel edges modulo 65536, left=phase
 * + 256*fault, right=millimetres for the current leg. No PWM in either. */
/* Single-tree V2. One CRC-protected start (no separate settings packet).
 * left=Hz, right=ticks [0:10], fraction index 1..3 [11:12], front [13], wet [14].
 * Configured RC_DEMO_PREPARE and RC_DEMO_JOB also accept zero ticks:
 * timed filming only, no distance creep. With zero ticks a direct job must
 * have zero back/exit times and may not drive. Normal navigation needs ticks.
 * Timed PREPARE bit 13: align on work, back up, wait for GO, front then work.
 * PROFILE: seq=active cycle Hz (0 idle), left/right=saved servo endpoints. */
/* 0.7.63: only a post-stop image may authorize coating. Distinct profile
 * ID keeps a mixed pair from accepting a new job through the web panel. */
enum { RC_WHEEL_RESET=0x26, RC_TREE_DEMO_JOB=0x27,
       RC_DEMO_EXIT=0x28, RC_DEMO_BACK=0x29, RC_DEMO_APPROACH=0x2a,
       RC_DEMO_GO=0x2b, RC_DEMO_JOB=0x2c, RC_DEMO_PREPARE=0x2d };
enum { RC_TREE_JOB=0x23, RC_TREE_PARKED=0x24, RC_TREE_SLOW=0x25, RC_STATUS_TREE_PROFILE=0x98 };
enum { RC_DRIVE=1, RC_STOP=2, RC_ARM=3, RC_UPPER=4, RC_ACTUATOR=10, RC_SPRAY=0x20, RC_TREE_FRAME=0x21, RC_MIXER_SET=0x22, RC_STATUS_TREE=0x96,
       RC_STATUS_DISARMED=0x80, RC_STATUS_ARMED=0x81, RC_STATUS_ESTOP=0x82,
       RC_STATUS_UPPER=0x83, RC_STATUS_CAMERA=0x84, RC_STATUS_ACTUATOR=0x85,
       RC_STATUS_UPPER_GPIO=0x86, RC_STATUS_DRIVE_LIMIT=0x87, RC_STATUS_SERVO_TX=0x89,
       RC_STATUS_SPRAY=0x8a, RC_STATUS_SPRAY_POSITION=0x8b,
       RC_STATUS_ENCODER_12=0x8c, RC_STATUS_ENCODER_34=0x8d, RC_STATUS_ENCODER_MODE=0x8e, RC_STATUS_SPRAY_CAL=0x8f, RC_STATUS_SPRAY_CONFIG=0x93,
       RC_STATUS_SLIDE_LIMITS=0x94, RC_STATUS_SPRAY_RANGE=0x95 };
/* Encoder pairs carry signed A-falling edges/s. Mode carries enable level and
 * latched wheel fault bits; payload zero means feedback unavailable. */
enum { RC_WHEEL_OFF, RC_WHEEL_OBSERVE, RC_WHEEL_CLOSED_LOOP };
/* Spray status: seq=last command, left=state and flags, right=stop reason in high byte, result in low byte.
 * Position: left/right encode the low/high words of the signed pulse count. */
enum { RC_SPRAY_ENTER=1, RC_SPRAY_HEARTBEAT, RC_SPRAY_EXIT, RC_SPRAY_DIRECTION,
       RC_SPRAY_JOG, RC_SPRAY_MARK_LOW, RC_SPRAY_MARK_HIGH, RC_SPRAY_SERVO_TRIM,
       RC_SPRAY_MARK_OPEN, RC_SPRAY_MARK_CLOSE, RC_SPRAY_START_DRY, RC_SPRAY_START_WET, RC_SPRAY_JOG_RATE,
       RC_SPRAY_HOLD_SLIDE, RC_SPRAY_HOLD_SERVO, RC_SPRAY_RESET_CAL, RC_SPRAY_SAVE,
       RC_SPRAY_AUTO_DRY, RC_SPRAY_AUTO_WET, RC_SPRAY_AUTO_LIMITS,
       RC_SPRAY_WORK_PERCENT, RC_SPRAY_RESET_SLIDE, RC_TREE_DRY, RC_TREE_WET };
typedef enum {
    SPRAY_STOP_OPERATOR=1, SPRAY_STOP_LINK, SPRAY_STOP_ESTOP,
    SPRAY_STOP_SLIDE, SPRAY_STOP_SERVO, SPRAY_STOP_UART, SPRAY_STOP_POSITION,
    SPRAY_STOP_SAVE, SPRAY_STOP_CYCLE_DEADLINE, SPRAY_STOP_LIMIT,
    SPRAY_STOP_LIMIT_TIMEOUT, SPRAY_STOP_LIMIT_CONFLICT
} spray_stop_reason_t;

enum { RC_SPRAY_OK=1, RC_SPRAY_REJECTED=2 };
enum { RC_SPRAY_STATE_MASK=15, RC_SPRAY_LOW_SET=16, RC_SPRAY_HIGH_SET=32, RC_SPRAY_OPEN_SET=64,
       RC_SPRAY_CLOSE_SET=128, RC_SPRAY_RUNNING_PUMP=256, RC_SPRAY_BUSY=512,
       RC_SPRAY_UP_A=1024, RC_SPRAY_READY=2048, RC_SPRAY_PAUSED=4096,
       RC_SPRAY_RESUME_SUPPORTED=8192, RC_SPRAY_STATUS_TAG=0x4000 };
enum { RC_SPRAY_CFG_AUTONOMOUS=1, RC_SPRAY_CFG_STORED=2, RC_SPRAY_CFG_NEEDS_LOW=4,
       RC_SPRAY_CFG_HOLDING=8, RC_SPRAY_CFG_READY=16, RC_SPRAY_CFG_LIMITS=32,
       RC_SPRAY_CFG_SLIDE_STORED=64 };
/* NC-to-GND contacts: HIGH means pressed OR an open wire. Raw inputs stop
 * pulses immediately; stable flags are for calibration and human display. */
enum { RC_LIMIT_LOW_RAW=1, RC_LIMIT_HIGH_RAW=2, RC_LIMIT_LOW_STABLE=4,
       RC_LIMIT_HIGH_STABLE=8, RC_LIMIT_DOWN_BLOCKED=16, RC_LIMIT_UP_BLOCKED=32 };
#define RC_LIMIT_STATUS_TAG 0x4c01
/* RC_STATUS_SERVO_TX: seq=completed frames, left=last transmitted target, right=0. */
/* RC_STATUS_DRIVE_LIMIT: left=PWM limit in permille, right=0. */
/* Optional diagnostics: left=CH1/CH2 output latch mask (ODR), right=input
 * pin mask (IDR). Neither is load voltage, gate voltage or motor feedback. */
/* Slide commands are finite pulse bursts. Servo commands carry direction +/-1. */
enum { RC_TEST_IDLE=0, RC_TEST_SLIDE_A=1, RC_TEST_SLIDE_B=2, RC_TEST_SERVO=3, RC_TEST_SERVO_ONCE=4,
       RC_TEST_SLIDE_HOLD_A=5, RC_TEST_SLIDE_HOLD_B=6 };
#define RC_TEST_SLIDE_MAX_STEPS 40
#define RC_TEST_SLIDE_MIN_HZ 16
#define RC_TEST_SLIDE_MAX_HZ 3600
#define RC_TEST_HOLD_MS 240u
#define RC_TEST_TAG 0x0300
#define RC_TEST_SERVO_READY 4u
#define RC_TEST_SLIDE_READY 8u
#define RC_TEST_SLIDE_HOLD_READY 16u
#define RC_ACTUATOR_PROTOCOL "zp10s-finite-v1"
/* RC_STATUS_CAMERA: seq=SPI attempts, left=valid responses, right bit0=SPI init,
 * bit1=READY input, bit2=USB Host init, bit3=USB attach, bits 4..7=USB camera state. */
/* RC_UPPER: left=CH1/CH2 bit mask, right=0. Reserved CH3/4 stay LOW.
 * RC_STATUS_UPPER: left=applied GPIO mask, right=1 (active-high protocol v1).
 * A report confirms MCU output commands, not motor current or motion. */
/* New controllers advertise independent CH1 in UPPER_GPIO.left bit 8.
 * Its seq is the CH1 revision. SET.left=level, SET.right=expected revision. */
#define RC_MIXER_CAP 0x100
#define RC_UPPER_MIXER 1u
#define RC_UPPER_PUMP 2u
#define RC_UPPER_MASK 3u
#define RC_UPPER_STATUS_TAG 1
typedef struct { uint8_t type; uint16_t seq; int16_t left, right; } rc_frame_t;
typedef struct { uint8_t bytes[RC_FRAME_SIZE]; uint8_t used; } rc_parser_t;
uint16_t rc_crc16(const uint8_t *data, size_t size);
void rc_encode(uint8_t out[RC_FRAME_SIZE], const rc_frame_t *frame);
int rc_feed(rc_parser_t *parser, uint8_t byte, rc_frame_t *frame);
#ifdef __cplusplus
}
#endif
#endif
