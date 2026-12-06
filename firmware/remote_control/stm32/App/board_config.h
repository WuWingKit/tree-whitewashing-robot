#ifndef BOARD_CONFIG_H
#define BOARD_CONFIG_H
/* M1=left front, M2=left rear, M3=right front, M4=right rear.
 * Raise all wheels and verify each sign before driving on the ground. */
#if ROBOT_WIRING_PROFILE == 2
/* V4.2 bench feedback: all four motors ran opposite to the requested fore/aft. */
#define MOTOR1_SIGN -1
#define MOTOR2_SIGN -1
#define MOTOR3_SIGN  1
#define MOTOR4_SIGN  1
/* Owner's V4.2 bench: forward/backward are correct, both turns reversed.
 * Exchange logical sides while preserving each motor's electrical polarity. */
#define MOTOR_LOGICAL_SIDES {1,1,0,0}
#else
#define MOTOR1_SIGN  1
#define MOTOR2_SIGN  1
#define MOTOR3_SIGN -1
#define MOTOR4_SIGN -1
#define MOTOR_LOGICAL_SIDES {0,0,1,1}
#endif
/* To test one channel at a time: 0x01, 0x02, 0x04, 0x08; all four: 0x0f. */
#define MOTOR_ENABLE_MASK 0x0f
/* Default build keeps the capture pins idle until the feedback harness is fitted.
 * 1 = measure only, 2 = speed PID. Signs and full scale are commissioning values. */
#ifndef ROBOT_WHEEL_MODE
#define ROBOT_WHEEL_MODE 0
#endif
#ifndef ROBOT_ENCODER_SIGN
#define ROBOT_ENCODER_SIGN {-1,-1,1,1}
#endif
#ifndef ROBOT_WHEEL_FULL_SCALE_CPS
#define ROBOT_WHEEL_FULL_SCALE_CPS 1200
#endif
#define PWM_PERIOD 8399u /* 168 MHz / 8400 = 20 kHz, prescaler 0 */
#endif
