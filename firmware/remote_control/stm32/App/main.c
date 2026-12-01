/* Project-specific adaptation using ST HAL from the user's ALIENTEK package.
 * See SOURCE_REVIEW.md; no F103 binary or vendor application copied unchanged. */
#include "stm32f4xx_hal.h"
#include "board_config.h"
#include "robot_pinmap.h"
#include "rc_control.h"
#include "rc_sensor_guard.h"
#include "tof.h"
#include <stdbool.h>
#ifdef TREE_F407_UVC
#include "camera_f407.h"
#endif

static TIM_HandleTypeDef pwm;
static UART_HandleTypeDef serial;
static IWDG_HandleTypeDef watchdog;
static rc_control_t control;
static rc_guard_t sensor_guard;
static uint16_t range_seq[3];
static uint8_t range_seen[3];
static rc_parser_t parser;
static volatile uint8_t rx[128],head,tail,rx_fault;
static volatile uint8_t tx[128],tx_head,tx_tail;
static const uint32_t channels[]={TIM_CHANNEL_1,TIM_CHANNEL_2,TIM_CHANNEL_3,TIM_CHANNEL_4};
static GPIO_TypeDef *const dir1[]={ROBOT_MOTOR1_IN1_PORT,ROBOT_MOTOR2_IN1_PORT,ROBOT_MOTOR3_IN1_PORT,ROBOT_MOTOR4_IN1_PORT};
static GPIO_TypeDef *const dir2[]={ROBOT_MOTOR1_IN2_PORT,ROBOT_MOTOR2_IN2_PORT,ROBOT_MOTOR3_IN2_PORT,ROBOT_MOTOR4_IN2_PORT};
static const uint16_t pins1[]={ROBOT_MOTOR1_IN1_PIN,ROBOT_MOTOR2_IN1_PIN,ROBOT_MOTOR3_IN1_PIN,ROBOT_MOTOR4_IN1_PIN};
static const uint16_t pins2[]={ROBOT_MOTOR1_IN2_PIN,ROBOT_MOTOR2_IN2_PIN,ROBOT_MOTOR3_IN2_PIN,ROBOT_MOTOR4_IN2_PIN};
static const int signs[]={MOTOR1_SIGN,MOTOR2_SIGN,MOTOR3_SIGN,MOTOR4_SIGN};
static const uint8_t motor_sides[]=MOTOR_LOGICAL_SIDES;

#if ROBOT_HAS_UPPER_ACTUATORS
static uint8_t applied_test;
static uint16_t applied_test_seq;
static bool limits_verified;
static uint16_t limits_released, limits_observed, limits_sample;
static uint32_t limits_sample_at;
static uint16_t work_remaining;
static uint16_t applied_clamp;

static uint16_t limits_raw(void) {
    return (HAL_GPIO_ReadPin(ROBOT_LIMIT_LOW_PORT,ROBOT_LIMIT_LOW_PIN)==GPIO_PIN_SET?RC_TEST_LIMIT_LOW:0u) |
           (HAL_GPIO_ReadPin(ROBOT_LIMIT_HIGH_PORT,ROBOT_LIMIT_HIGH_PIN)==GPIO_PIN_SET?RC_TEST_LIMIT_HIGH:0u);
}

/* Keep the outputs low when idle. PG6/ENA remains at its existing idle level:
 * stopping pulse output does not release the motor or claim mechanical holding. */
static void test_stop_outputs(void) {
    TIM8->CCMR1=TIM_OCMODE_FORCED_INACTIVE;TIM8->CR1=TIM_CR1_OPM;
    if(!control.clamp_us) {TIM4->CCMR1=TIM_OCMODE_FORCED_INACTIVE;TIM4->CR1=0;}
    applied_test=RC_TEST_IDLE;
    work_remaining=0;
}

static void test_init(void) {
    GPIO_InitTypeDef g={0};
    __HAL_RCC_TIM8_CLK_ENABLE();__HAL_RCC_TIM4_CLK_ENABLE();
    test_stop_outputs();
    TIM8->PSC=167;TIM8->ARR=4999;TIM8->CCR1=2500; /* 168 MHz -> 200 Hz, 2.5 ms active */
    TIM8->CCER=TIM_CCER_CC1E;TIM8->BDTR=TIM_BDTR_MOE;
    TIM4->PSC=83;TIM4->ARR=19999;TIM4->CCER=TIM_CCER_CC1E; /* 84 MHz -> 50 Hz */
    g.Mode=GPIO_MODE_AF_PP;g.Pull=GPIO_PULLDOWN;g.Speed=GPIO_SPEED_FREQ_LOW;
    g.Pin=ROBOT_STEP_PULSE_PIN;g.Alternate=GPIO_AF3_TIM8;HAL_GPIO_Init(ROBOT_STEP_PULSE_PORT,&g);
    g.Pin=ROBOT_SERVO_PIN;g.Alternate=GPIO_AF2_TIM4;HAL_GPIO_Init(ROBOT_SERVO_PORT,&g);
}

static void test_outputs(uint32_t now) {
    uint16_t raw=limits_raw();
    if(!control.armed) limits_verified=false;
    if(control.test_mode==RC_TEST_LIMITS && applied_test==RC_TEST_LIMITS && applied_test_seq==control.test_seq) {
        if(raw!=limits_sample) {limits_sample=raw;limits_sample_at=now;}
        if((uint32_t)(now-limits_sample_at)>=30u) {
            limits_observed|=raw^limits_released;
            if(limits_observed==(RC_TEST_LIMIT_LOW|RC_TEST_LIMIT_HIGH) && raw==limits_released) {
                limits_verified=true;control.test_mode=RC_TEST_IDLE;
            }
        }
    }
    if(control.test_mode==RC_TEST_SLIDE_A || control.test_mode==RC_TEST_SLIDE_B || RC_IS_WORK(control.test_mode)) {
        if(RC_IS_WORK(control.test_mode) && (!limits_verified || raw!=limits_released)) {
            rc_control_stop(&control,now);test_stop_outputs();return;
        }
        if(RC_IS_WORK(control.test_mode) && applied_test==control.test_mode && applied_test_seq==control.test_seq &&
           !(TIM8->CR1&TIM_CR1_CEN)) {
            if(work_remaining) {
                uint16_t chunk=work_remaining>RC_TEST_MAX_STEPS?RC_TEST_MAX_STEPS:work_remaining;
                work_remaining=(uint16_t)(work_remaining-chunk);
                TIM8->RCR=chunk-1u;TIM8->EGR=TIM_EGR_UG;TIM8->CR1=TIM_CR1_OPM|TIM_CR1_CEN;
            } else {control.test_mode=RC_TEST_IDLE;control.upper_output=0;}
        }
        if(!limits_verified || raw!=limits_released || (applied_test!=RC_TEST_IDLE && applied_test_seq==control.test_seq &&
                             !(TIM8->CR1&TIM_CR1_CEN) && !RC_IS_WORK(control.test_mode))) control.test_mode=RC_TEST_IDLE;
    }
    if(applied_test!=RC_TEST_IDLE && (!control.test_mode || applied_test_seq!=control.test_seq))
        test_stop_outputs();
    if(!control.test_mode || applied_test!=RC_TEST_IDLE) return;
    if(control.test_mode==RC_TEST_LIMITS) {
        limits_verified=false;limits_released=limits_sample=raw;limits_observed=0;limits_sample_at=now;
    } else if(control.test_mode==RC_TEST_SERVO) {
        TIM4->CCR1=20000u-control.test_value;TIM4->EGR=TIM_EGR_UG;
        TIM4->CCMR1=TIM_OCMODE_PWM2;TIM4->CR1=TIM_CR1_CEN;
    } else {
        uint16_t chunk=control.test_value;
        int direction_a=control.test_mode==RC_TEST_SLIDE_A || control.test_mode==RC_WORK_MOVE_A || control.test_mode==RC_WORK_SPRAY_A;
        HAL_GPIO_WritePin(ROBOT_STEP_DIRECTION_PORT,ROBOT_STEP_DIRECTION_PIN,direction_a?GPIO_PIN_SET:GPIO_PIN_RESET);
        /* One-pulse mode with repetition counter bounds the total pulses in hardware.
         * PWM2 holds the line low for DIR setup and returns low at the final update. */
        if(RC_IS_WORK(control.test_mode) && chunk>RC_TEST_MAX_STEPS) chunk=RC_TEST_MAX_STEPS;
        work_remaining=RC_IS_WORK(control.test_mode)?(uint16_t)(control.test_value-chunk):0;
        TIM8->RCR=chunk-1u;TIM8->EGR=TIM_EGR_UG;
        TIM8->CCMR1=TIM_OCMODE_PWM2;TIM8->CR1=TIM_CR1_OPM|TIM_CR1_CEN;
    }
    applied_test=control.test_mode;applied_test_seq=control.test_seq;
}
#endif

static void outputs(void) {
    unsigned i;
#if ROBOT_HAS_UPPER_ACTUATORS
    /* Confirmed by the module owner: HIGH=ON, LOW=OFF. */
    uint8_t mask=control.armed && !control.estop?control.upper_output:0;
    HAL_GPIO_WritePin(ROBOT_IRF1_PORT,ROBOT_IRF1_PIN,(mask&RC_UPPER_MIXER)?GPIO_PIN_SET:GPIO_PIN_RESET);
    HAL_GPIO_WritePin(ROBOT_IRF2_PORT,ROBOT_IRF2_PIN,(mask&RC_UPPER_PUMP)?GPIO_PIN_SET:GPIO_PIN_RESET);
    HAL_GPIO_WritePin(ROBOT_IRF3_PORT,ROBOT_IRF3_PIN,GPIO_PIN_RESET);
    HAL_GPIO_WritePin(ROBOT_IRF4_PORT,ROBOT_IRF4_PIN,GPIO_PIN_RESET);
    if(control.clamp_us) {
        if(applied_clamp!=control.clamp_us || !(TIM4->CR1&TIM_CR1_CEN)) {
            TIM4->CCR1=20000u-control.clamp_us;TIM4->EGR=TIM_EGR_UG;
            TIM4->CCMR1=TIM_OCMODE_PWM2;TIM4->CR1=TIM_CR1_CEN;
        }
        applied_clamp=control.clamp_us;
    } else if(applied_clamp) {
        TIM4->CCMR1=TIM_OCMODE_FORCED_INACTIVE;TIM4->CR1=0;applied_clamp=0;
    }
#endif
    for(i=0;i<4;i++) {
        int value=control.output[motor_sides[i]]*signs[i];
        if(!(MOTOR_ENABLE_MASK&(1u<<i))) value=0;
        /* PWM is zero BEFORE changing direction. Never PWM the IN pins. */
        if(!value) {
            __HAL_TIM_SET_COMPARE(&pwm,channels[i],0);
            HAL_GPIO_WritePin(dir1[i],pins1[i],GPIO_PIN_RESET);
            HAL_GPIO_WritePin(dir2[i],pins2[i],GPIO_PIN_RESET);
        } else {
            HAL_GPIO_WritePin(dir1[i],pins1[i],value>0?GPIO_PIN_RESET:GPIO_PIN_SET);
            HAL_GPIO_WritePin(dir2[i],pins2[i],value>0?GPIO_PIN_SET:GPIO_PIN_RESET);
            if(value<0) value=-value;
            __HAL_TIM_SET_COMPARE(&pwm,channels[i],(uint32_t)value*(PWM_PERIOD+1)/1000u);
        }
    }
}
static void fatal(void) {
    /* Works even before HAL PWM initialization; reset drives pins to inputs. */
    __HAL_RCC_TIM1_CLK_ENABLE();TIM1->CCR1=0;TIM1->CCR2=0;TIM1->CCR3=0;TIM1->CCR4=0;
    TIM1->BDTR&=~TIM_BDTR_MOE;
#if ROBOT_HAS_UPPER_ACTUATORS
    __HAL_RCC_GPIOA_CLK_ENABLE();__HAL_RCC_GPIOD_CLK_ENABLE();__HAL_RCC_GPIOG_CLK_ENABLE();
    HAL_GPIO_WritePin(ROBOT_IRF1_PORT,ROBOT_IRF1_PIN,GPIO_PIN_RESET);
    HAL_GPIO_WritePin(ROBOT_IRF2_PORT,ROBOT_IRF2_PIN,GPIO_PIN_RESET);
    HAL_GPIO_WritePin(ROBOT_IRF3_PORT,ROBOT_IRF3_PIN,GPIO_PIN_RESET);
    HAL_GPIO_WritePin(ROBOT_IRF4_PORT,ROBOT_IRF4_PIN,GPIO_PIN_RESET);
#endif
    __disable_irq();while(1) {} /* IWDG resets if it was already started. */
}
static void check(HAL_StatusTypeDef status) {if(status!=HAL_OK) fatal();}
static void clock_init(void) {
    RCC_OscInitTypeDef o={0};RCC_ClkInitTypeDef c={0};
    __HAL_RCC_PWR_CLK_ENABLE();
    __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);
    /* ALIENTEK F407 board: HSE 8 MHz, 336/8/2 => 168 MHz. */
    o.OscillatorType=RCC_OSCILLATORTYPE_HSE;o.HSEState=RCC_HSE_ON;
    o.PLL.PLLState=RCC_PLL_ON;o.PLL.PLLSource=RCC_PLLSOURCE_HSE;
    o.PLL.PLLM=8;o.PLL.PLLN=336;o.PLL.PLLP=RCC_PLLP_DIV2;o.PLL.PLLQ=7;
    check(HAL_RCC_OscConfig(&o));
    c.ClockType=RCC_CLOCKTYPE_SYSCLK|RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
    c.SYSCLKSource=RCC_SYSCLKSOURCE_PLLCLK;c.AHBCLKDivider=RCC_SYSCLK_DIV1;
    c.APB1CLKDivider=RCC_HCLK_DIV4;c.APB2CLKDivider=RCC_HCLK_DIV2;
    check(HAL_RCC_ClockConfig(&c,FLASH_LATENCY_5));
}
static void gpio_init(void) {
    GPIO_InitTypeDef g={0};unsigned i;
    __HAL_RCC_GPIOA_CLK_ENABLE();__HAL_RCC_GPIOD_CLK_ENABLE();
    __HAL_RCC_GPIOE_CLK_ENABLE();__HAL_RCC_GPIOF_CLK_ENABLE();__HAL_RCC_GPIOG_CLK_ENABLE();
    /* Disable board SRAM (CS PG10). Do NOT enable FSMC or SRAM routines. */
    HAL_GPIO_WritePin(GPIOG,GPIO_PIN_10,GPIO_PIN_SET);
    g.Pin=GPIO_PIN_10;g.Mode=GPIO_MODE_OUTPUT_PP;g.Speed=GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOG,&g);
    for(i=0;i<4;i++) {
        HAL_GPIO_WritePin(dir1[i],pins1[i],GPIO_PIN_RESET);
        HAL_GPIO_WritePin(dir2[i],pins2[i],GPIO_PIN_RESET);
        g.Pin=pins1[i];HAL_GPIO_Init(dir1[i],&g);
        g.Pin=pins2[i];HAL_GPIO_Init(dir2[i],&g);
    }
#if ROBOT_HAS_UPPER_ACTUATORS
    /* V2 carrier: initialise new outputs without issuing motion or pump commands.
     * High MCU PUL/DIR/ENA drives an NPN sink (active-low at driver minus input).
     * Driver ENA behavior is vendor-specific; no claim of torque-off here. */
    __HAL_RCC_GPIOB_CLK_ENABLE();__HAL_RCC_GPIOC_CLK_ENABLE();
    g.Mode=GPIO_MODE_OUTPUT_PP;g.Pull=GPIO_NOPULL;g.Speed=GPIO_SPEED_FREQ_LOW;
#define UPPER_OFF(name) do { HAL_GPIO_WritePin(name##_PORT,name##_PIN,GPIO_PIN_RESET); g.Pin=name##_PIN; HAL_GPIO_Init(name##_PORT,&g); } while(0)
    UPPER_OFF(ROBOT_STEP_PULSE);UPPER_OFF(ROBOT_STEP_DIRECTION);UPPER_OFF(ROBOT_STEP_ENABLE);
    UPPER_OFF(ROBOT_SERVO);
    /* Preload LOW before switching to push-pull outputs. CH3/4 remain off. */
    g.Pull=GPIO_PULLDOWN;
    UPPER_OFF(ROBOT_IRF1);UPPER_OFF(ROBOT_IRF2);
    UPPER_OFF(ROBOT_IRF3);UPPER_OFF(ROBOT_IRF4);
#undef UPPER_OFF
    g.Mode=GPIO_MODE_INPUT;g.Pull=GPIO_PULLUP;
    g.Pin=ROBOT_LIMIT_LOW_PIN;HAL_GPIO_Init(ROBOT_LIMIT_LOW_PORT,&g);
    g.Pin=ROBOT_LIMIT_HIGH_PIN;HAL_GPIO_Init(ROBOT_LIMIT_HIGH_PORT,&g);
#endif
    /* Optional active-low stop button: PE0 -> normally-open button -> GND. */
    g.Pin=ROBOT_STOP_PIN;g.Mode=GPIO_MODE_INPUT;g.Pull=GPIO_PULLUP;HAL_GPIO_Init(ROBOT_STOP_PORT,&g);
    g.Pin=GPIO_PIN_9|GPIO_PIN_10;g.Mode=GPIO_MODE_OUTPUT_PP;g.Pull=GPIO_NOPULL;
    HAL_GPIO_WritePin(GPIOF,g.Pin,GPIO_PIN_SET);HAL_GPIO_Init(GPIOF,&g);
}
static void pwm_init(void) {
    GPIO_InitTypeDef g={0};TIM_OC_InitTypeDef oc={0};unsigned i;
    __HAL_RCC_TIM1_CLK_ENABLE();
    pwm.Instance=TIM1;pwm.Init.Prescaler=0;pwm.Init.Period=PWM_PERIOD;
    pwm.Init.CounterMode=TIM_COUNTERMODE_UP;pwm.Init.ClockDivision=TIM_CLOCKDIVISION_DIV1;
    pwm.Init.RepetitionCounter=0;check(HAL_TIM_PWM_Init(&pwm));
    oc.OCMode=TIM_OCMODE_PWM1;oc.Pulse=0;oc.OCPolarity=TIM_OCPOLARITY_HIGH;
    oc.OCNPolarity=TIM_OCNPOLARITY_HIGH;oc.OCFastMode=TIM_OCFAST_DISABLE;
    for(i=0;i<4;i++) check(HAL_TIM_PWM_ConfigChannel(&pwm,&oc,channels[i]));
    g.Pin=GPIO_PIN_9|GPIO_PIN_11|GPIO_PIN_13|GPIO_PIN_14;g.Mode=GPIO_MODE_AF_PP;
    g.Pull=GPIO_PULLDOWN;g.Speed=GPIO_SPEED_FREQ_HIGH;g.Alternate=GPIO_AF1_TIM1;
    HAL_GPIO_Init(GPIOE,&g);
    for(i=0;i<4;i++) check(HAL_TIM_PWM_Start(&pwm,channels[i]));
}
static void uart_init(void) {
    GPIO_InitTypeDef g={0};
    __HAL_RCC_USART2_CLK_ENABLE();
    g.Pin=ROBOT_STM_UART_TX_PIN|ROBOT_STM_UART_RX_PIN;g.Mode=GPIO_MODE_AF_PP;g.Pull=GPIO_PULLUP;
    g.Speed=GPIO_SPEED_FREQ_HIGH;g.Alternate=GPIO_AF7_USART2;HAL_GPIO_Init(GPIOA,&g);
    serial.Instance=USART2;serial.Init.BaudRate=115200;
    serial.Init.WordLength=UART_WORDLENGTH_8B;serial.Init.StopBits=UART_STOPBITS_1;
    serial.Init.Parity=UART_PARITY_NONE;serial.Init.Mode=UART_MODE_TX_RX;
    serial.Init.HwFlowCtl=UART_HWCONTROL_NONE;serial.Init.OverSampling=UART_OVERSAMPLING_16;
    check(HAL_UART_Init(&serial));
    HAL_NVIC_SetPriority(USART2_IRQn,2,0);HAL_NVIC_EnableIRQ(USART2_IRQn);
    __HAL_UART_ENABLE_IT(&serial,UART_IT_RXNE);__HAL_UART_ENABLE_IT(&serial,UART_IT_ERR);
}
void USART2_IRQHandler(void) {
    uint32_t status=USART2->SR;
    if(status&(USART_SR_RXNE|USART_SR_ORE|USART_SR_FE|USART_SR_NE|USART_SR_PE)) {
        uint8_t byte=(uint8_t)USART2->DR;
        if(status&(USART_SR_ORE|USART_SR_FE|USART_SR_NE|USART_SR_PE)) rx_fault=1;
        else if(status&USART_SR_RXNE) {
            uint8_t next=(uint8_t)((head+1u)&127u);
            if(next==tail) rx_fault=1;
            else {rx[head]=byte;head=next;}
        }
    }
    if((status&USART_SR_TXE) && (USART2->CR1&USART_CR1_TXEIE)) {
        if(tx_tail==tx_head) __HAL_UART_DISABLE_IT(&serial,UART_IT_TXE);
        else {
            USART2->DR=tx[tx_tail];
            tx_tail=(uint8_t)((tx_tail+1u)&127u);
        }
    }
}
static bool uart_send_frame(const uint8_t *frame) {
    uint8_t next=tx_head;
    unsigned i;
    if(((tx_tail+127u-next)&127u)<RC_FRAME_SIZE) return false;
    for(i=0;i<RC_FRAME_SIZE;i++) {
        tx[next]=frame[i];
        next=(uint8_t)((next+1u)&127u);
    }
    tx_head=next;
    __HAL_UART_ENABLE_IT(&serial,UART_IT_TXE);
    return true;
}
void SysTick_Handler(void) {HAL_IncTick();}
void HardFault_Handler(void) {fatal();}
void MemManage_Handler(void) {fatal();}
void BusFault_Handler(void) {fatal();}
void UsageFault_Handler(void) {fatal();}

void robot_control_poll(void) {
        static uint32_t last_status;
        uint8_t raw[RC_FRAME_SIZE];rc_frame_t frame;
        uint32_t now=HAL_GetTick();unsigned budget=64;
        rc_control_estop(&control,HAL_GPIO_ReadPin(ROBOT_STOP_PORT,ROBOT_STOP_PIN)==GPIO_PIN_RESET,now);
        if(rx_fault) {
            __disable_irq();tail=head;rx_fault=0;__enable_irq();
            parser.used=0;rc_control_stop(&control,now);
        }
        while(tail!=head && budget--) {
            uint8_t byte=rx[tail];tail=(uint8_t)((tail+1u)&127u);
            if(rc_feed(&parser,byte,&frame)) {
                if(frame.type==RC_GUARD_CONFIG || frame.type==RC_GUARD_ENABLE) {
                    if(!control.armed && !control.upper_output && !control.test_mode &&
                       !control.output[0] && !control.output[1]) {
                        if(frame.type==RC_GUARD_CONFIG && frame.left>=0)
                            (void)rc_guard_config(&sensor_guard,(unsigned)frame.left,frame.right);
                        else if(frame.type==RC_GUARD_ENABLE && !frame.right && (frame.left==0 || frame.left==1))
                            (void)rc_guard_enable(&sensor_guard,frame.left);
                    }
                    continue;
                }
#if !ROBOT_HAS_UPPER_ACTUATORS
                if(frame.type==RC_UPPER || frame.type==RC_ACTUATOR || frame.type==RC_WORK || frame.type==RC_CLAMP) continue;
#else
                if(frame.type==RC_STOP || frame.type==RC_ARM) limits_verified=false;
                if(frame.type==RC_ACTUATOR && (frame.left==RC_TEST_SLIDE_A || frame.left==RC_TEST_SLIDE_B) &&
                   (!limits_verified || limits_raw()!=limits_released)) continue;
                if(frame.type==RC_WORK && (!sensor_guard.enabled || rc_guard_check(&sensor_guard,now,1) ||
                   !limits_verified || limits_raw()!=limits_released)) continue;
                if(frame.type==RC_CLAMP && (!sensor_guard.enabled || rc_guard_check(&sensor_guard,now,1))) continue;
#endif
                rc_control_command(&control,&frame,now);
            }
        }
        rc_control_tick(&control,now);
        if(sensor_guard.enabled && control.armed &&
           rc_guard_check(&sensor_guard,now,(control.upper_output&RC_UPPER_PUMP)!=0 || control.clamp_us!=0)) rc_control_stop(&control,now);
        if(sensor_guard.enabled && (control.upper_output&RC_UPPER_PUMP) &&
           (control.target[0] || control.target[1] || control.output[0] || control.output[1])) rc_control_stop(&control,now);
#if ROBOT_HAS_UPPER_ACTUATORS
        test_outputs(now);
#endif
        outputs();
        if((uint32_t)(now-last_status)>=100u) {
            last_status=now;frame.type=control.estop?RC_STATUS_ESTOP:
                (control.armed?RC_STATUS_ARMED:RC_STATUS_DISARMED);
            frame.seq=control.last_seq;frame.left=control.output[0];frame.right=control.output[1];
            rc_encode(raw,&frame);
            if(!uart_send_frame(raw)) {
                rc_control_stop(&control,now);outputs();
            }
#if ROBOT_HAS_UPPER_ACTUATORS
            frame.type=RC_STATUS_UPPER;frame.seq=control.upper_seq;
            frame.left=control.upper_output;frame.right=RC_UPPER_STATUS_TAG;
            rc_encode(raw,&frame);
            if(!uart_send_frame(raw)) {
                rc_control_stop(&control,now);outputs();
                test_outputs(now);
            }
            frame.type=RC_STATUS_ACTUATOR;frame.seq=control.test_seq;
            { uint16_t raw=limits_raw();
              frame.left=applied_test;frame.right=RC_TEST_TAG|RC_TEST_PWM_READY|(raw<<4);
              if(limits_verified) frame.right|=RC_TEST_SLIDE_READY;
              if(limits_verified || applied_test==RC_TEST_LIMITS) frame.right|=raw^limits_released;
            }
            rc_encode(raw,&frame);(void)uart_send_frame(raw);
            frame.type=RC_STATUS_UPPER_GPIO;frame.seq=control.upper_seq;
            frame.left=((ROBOT_IRF1_PORT->ODR&ROBOT_IRF1_PIN)?RC_UPPER_MIXER:0u) |
                       ((ROBOT_IRF2_PORT->ODR&ROBOT_IRF2_PIN)?RC_UPPER_PUMP:0u);
            frame.right=(HAL_GPIO_ReadPin(ROBOT_IRF1_PORT,ROBOT_IRF1_PIN)?RC_UPPER_MIXER:0u) |
                        (HAL_GPIO_ReadPin(ROBOT_IRF2_PORT,ROBOT_IRF2_PIN)?RC_UPPER_PUMP:0u);
            rc_encode(raw,&frame);(void)uart_send_frame(raw);
#endif
            frame.type=RC_STATUS_GUARD;frame.seq=control.last_seq;
            frame.left=(int16_t)rc_guard_flags(&sensor_guard,now);
            frame.right=(int16_t)rc_guard_check(&sensor_guard,now,1);
            rc_encode(raw,&frame);(void)uart_send_frame(raw);
            frame.type=RC_STATUS_CLAMP;frame.seq=control.clamp_seq;
            frame.left=(int16_t)control.clamp_us;frame.right=RC_CLAMP_TAG;
            rc_encode(raw,&frame);(void)uart_send_frame(raw);
#ifdef TREE_F407_UVC
            uint16_t attempts, acks;
            frame.type=RC_STATUS_CAMERA;
            frame.right=(int16_t)camera_f407_diag(&attempts,&acks);
            frame.seq=attempts;frame.left=(int16_t)acks;
            rc_encode(raw,&frame);(void)uart_send_frame(raw);
#endif
        }
        HAL_GPIO_WritePin(GPIOF,GPIO_PIN_9,control.armed?GPIO_PIN_RESET:GPIO_PIN_SET);
        HAL_GPIO_WritePin(GPIOF,GPIO_PIN_10,(now/500u)&1u?GPIO_PIN_RESET:GPIO_PIN_SET);
        tof_tick(now);
        { unsigned index;int16_t mm,status;uint16_t seq;
          if(tof_report(now,&index,&mm,&status,&seq)) {
            if(index<3 && (!range_seen[index] || range_seq[index]!=seq)) {
                range_seen[index]=1;range_seq[index]=seq;
                rc_guard_update(&sensor_guard,index,mm,status,now);
                /* Cut outputs on the same poll as a newly invalid/near sample. */
                if(sensor_guard.enabled && control.armed &&
                   rc_guard_check(&sensor_guard,now,(control.upper_output&RC_UPPER_PUMP)!=0 || control.clamp_us!=0)) {
                    rc_control_stop(&control,now);
#if ROBOT_HAS_UPPER_ACTUATORS
                    test_stop_outputs();
#endif
                    outputs();
                }
            }
            frame.type=(uint8_t)(0x90u+index);frame.seq=seq;frame.left=mm;frame.right=status;
            rc_encode(raw,&frame);(void)uart_send_frame(raw);
          }
        }
        HAL_IWDG_Refresh(&watchdog);
}

int main(void) {
    HAL_Init();clock_init();gpio_init();pwm_init();uart_init();
#if ROBOT_HAS_UPPER_ACTUATORS
    test_init();
#endif
    rc_control_init(&control,HAL_GetTick());
    rc_guard_init(&sensor_guard);
    tof_init();
    watchdog.Instance=IWDG;watchdog.Init.Prescaler=IWDG_PRESCALER_64;
    watchdog.Init.Reload=500;check(HAL_IWDG_Init(&watchdog)); /* ~1s, LSI tolerance applies */
#ifdef TREE_F407_UVC
    camera_f407_init();
#endif
    while(1) {
        robot_control_poll();
#ifdef TREE_F407_UVC
        camera_f407_poll();
#endif
    }
}
