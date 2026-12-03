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
enum { RC_DRIVE=1, RC_STOP=2, RC_ARM=3, RC_UPPER=4, RC_ACTUATOR=10,
       RC_STATUS_DISARMED=0x80, RC_STATUS_ARMED=0x81, RC_STATUS_ESTOP=0x82,
       RC_STATUS_UPPER=0x83, RC_STATUS_CAMERA=0x84, RC_STATUS_ACTUATOR=0x85,
       RC_STATUS_UPPER_GPIO=0x86, RC_STATUS_DRIVE_LIMIT=0x87, RC_STATUS_SERVO_TX=0x89 };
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
