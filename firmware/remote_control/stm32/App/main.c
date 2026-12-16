/* Project-specific adaptation using ST HAL from the user's ALIENTEK package.
 * See SOURCE_REVIEW.md; no F103 binary or vendor application copied unchanged. */
#include "stm32f4xx_hal.h"
#include "board_config.h"
#include "robot_pinmap.h"
#include "rc_control.h"
#include "rc_spray_bench.h"
#include "rc_wheel_pid.h"
#include "wheel_encoder.h"
#include "tof.h"
#include <stdbool.h>
#ifdef TREE_STM32_SLOT
#include "stm32_ota.h"
static bool iap_confirmed;
static uint16_t iap_generation;
static uint32_t iap_started;
#endif
#ifdef TREE_F407_UVC
#include "camera_f407.h"
#endif

static TIM_HandleTypeDef pwm;
static UART_HandleTypeDef serial;
static IWDG_HandleTypeDef watchdog;
static rc_control_t control;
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

#if ROBOT_HAS_UPPER_ACTUATORS && ROBOT_WIRING_PROFILE == 2
#include "mixer.h"
#define TREE_MIXER 1
static mixer_state_t mixer;
#endif
#if ROBOT_HAS_UPPER_ACTUATORS
#include "spray_store.h"
#include "slide_axis.h"
static uint8_t applied_test;
static spray_bench_t spray;
static uint32_t servo_at,slide_at;
static uint16_t servo_position=1500,slide_hz;
static volatile uint8_t servo_index;
static volatile bool servo_uart_active;
static volatile uint16_t servo_tx_count, servo_last_sent;
static char servo_packet[15]="#255P1500T0100!";

bool upper_servo_uart_busy(void) {
    return servo_uart_active || control.test_mode==RC_TEST_SERVO ||
           control.test_mode==RC_TEST_SERVO_ONCE;
}

void USART1_IRQHandler(void) {
    const uint32_t status=USART1->SR;
    const uint32_t interrupts=USART1->CR1;
    if((interrupts&USART_CR1_TXEIE) && (status&USART_SR_TXE)) {
        USART1->DR=(uint8_t)servo_packet[servo_index++];
        if(servo_index==sizeof servo_packet)
            USART1->CR1=(interrupts&~USART_CR1_TXEIE)|USART_CR1_TCIE;
    } else if((interrupts&USART_CR1_TCIE) && (status&USART_SR_TC)) {
        USART1->CR1=interrupts&~USART_CR1_TCIE;
        GPIOB->BSRR=GPIO_PIN_6;
        GPIOB->MODER=(GPIOB->MODER&~(3u<<12))|(1u<<12);
#ifdef TREE_F407_UVC
        GPIOA->MODER=(GPIOA->MODER&~(3u<<18))|(2u<<18);
#endif
        servo_last_sent=servo_position;
        ++servo_tx_count;
        servo_uart_active=false;
    }
}

static bool servo_send(uint16_t target, uint32_t now) {
    if(servo_uart_active || !(USART1->SR&USART_SR_TC) || now-servo_at<100u) return false;
    int next=target;
    servo_position=target;
    for(unsigned i=9;i>5;--i) {servo_packet[i-1]=(char)('0'+next%10);next/=10;}
#ifdef TREE_F407_UVC
    /* Keep camera debug text and ZP10S frames on their respective TX pins. */
    GPIOA->BSRR=GPIO_PIN_9;
    GPIOA->MODER=(GPIOA->MODER&~(3u<<18))|(1u<<18);
#endif
    GPIOB->MODER=(GPIOB->MODER&~(3u<<12))|(2u<<12);
    /* TXE keeps the 15-byte frame contiguous even while USB/SPI is active.
     * Only TC switches the route back, after the final stop bit. */
    servo_index=0;servo_uart_active=true;servo_at=now;
    __DMB();
    USART1->CR1|=USART_CR1_TXEIE;
    return true;
}

static bool servo_jog(uint32_t now) {
    const int next=(int)servo_position+((int16_t)control.test_value>0?20:-20);
    return next<600 || next>2400 || servo_send((uint16_t)next,now);
}

/* Keep the outputs low when idle. PG6/ENA remains at its existing idle level:
 * stopping pulse output does not release the motor or claim mechanical holding. */
static void test_stop_outputs(void) {
    const uint32_t mask=__get_PRIMASK();__disable_irq();
    slide_axis_halt(false);__set_PRIMASK(mask);
    applied_test=RC_TEST_IDLE;
}

static void test_init(void) {
    GPIO_InitTypeDef g={0};
    __HAL_RCC_TIM8_CLK_ENABLE();__HAL_RCC_USART1_CLK_ENABLE();
    test_stop_outputs();
    TIM8->PSC=167;TIM8->ARR=4999;TIM8->CCR1=2500; /* 168 MHz -> 200 Hz, 2.5 ms active */
    TIM8->CCER=TIM_CCER_CC1E;TIM8->BDTR=TIM_BDTR_MOE;
    USART1->BRR=(HAL_RCC_GetPCLK2Freq()+57600u)/115200u;
    USART1->CR1=USART_CR1_UE|USART_CR1_TE;
    GPIOB->AFR[0]=(GPIOB->AFR[0]&~(15u<<24))|(7u<<24);
    GPIOB->BSRR=GPIO_PIN_6;
    HAL_NVIC_SetPriority(USART1_IRQn,2,0);HAL_NVIC_EnableIRQ(USART1_IRQn);
    g.Mode=GPIO_MODE_AF_PP;g.Pull=GPIO_PULLDOWN;g.Speed=GPIO_SPEED_FREQ_LOW;
    g.Pin=ROBOT_STEP_PULSE_PIN;g.Alternate=GPIO_AF3_TIM8;HAL_GPIO_Init(ROBOT_STEP_PULSE_PORT,&g);
    slide_limit_init();
}

static void slide_rate(uint16_t hz) {
    uint32_t ticks=(1000000u+hz-1u)/hz;
    TIM8->ARR=ticks-1u;TIM8->CCR1=ticks/2u;
}

static bool spray_slide_start(bool direction_a, uint16_t count, uint16_t hz) {
    return slide_axis_begin(direction_a,count,hz);
}

static spray_slide_t spray_slide_status(void) {
    if(slide_pulses.active) return SPRAY_SLIDE_RUNNING;
    return slide_pulses.limited?SPRAY_SLIDE_LIMIT:SPRAY_SLIDE_IDLE;
}

static bool spray_servo_busy(void) {return servo_uart_active;}

static void spray_shutdown(void) {
    HAL_GPIO_WritePin(ROBOT_IRF2_PORT,ROBOT_IRF2_PIN,GPIO_PIN_RESET);
    test_stop_outputs();
}

static const spray_outputs_t spray_io={
    spray_slide_start,spray_slide_status,servo_send,spray_servo_busy,spray_shutdown,spray_flash_save,
    slide_limit_flags,slide_completed
};

static uint16_t spray_flags(uint32_t now) {
    return RC_SPRAY_STATUS_TAG | RC_SPRAY_RESUME_SUPPORTED | (uint16_t)spray.state |
           ((spray_calibrating(&spray) && now-spray.lease_at>=RC_SPRAY_MCU_TIMEOUT_MS)?RC_SPRAY_PAUSED:0) |
           (spray.low_set?RC_SPRAY_LOW_SET:0) | (spray.high?RC_SPRAY_HIGH_SET:0) |
           (spray.opened?RC_SPRAY_OPEN_SET:0) | (spray.closed?RC_SPRAY_CLOSE_SET:0) |
           (spray.pump?RC_SPRAY_RUNNING_PUMP:0) | (spray.up_a?RC_SPRAY_UP_A:0) |
           ((spray.slide_delta || spray.servo_pending)?RC_SPRAY_BUSY:0) |
           (spray_ready(&spray)?RC_SPRAY_READY:0);
}

static void test_outputs(uint32_t now) {
    if((applied_test==RC_TEST_SLIDE_A || applied_test==RC_TEST_SLIDE_B ||
        applied_test==RC_TEST_SLIDE_HOLD_A || applied_test==RC_TEST_SLIDE_HOLD_B) &&
       !slide_pulses.active) control.test_mode=RC_TEST_IDLE;
    if(control.test_mode==RC_TEST_SERVO) (void)servo_jog(now);
    if(control.test_mode==RC_TEST_SERVO_ONCE && servo_jog(now)) control.test_mode=RC_TEST_IDLE;
    if(applied_test!=RC_TEST_IDLE && applied_test!=control.test_mode)
        test_stop_outputs();
    if((applied_test==RC_TEST_SLIDE_HOLD_A || applied_test==RC_TEST_SLIDE_HOLD_B) &&
       now-slide_at>=10u && slide_hz<control.test_value) {
        uint32_t next=(uint32_t)slide_hz+100u;
        slide_hz=(uint16_t)(next<control.test_value?next:control.test_value);
        slide_rate(slide_hz);slide_at=now;
    }
    if(!control.test_mode || applied_test!=RC_TEST_IDLE) return;
    const bool holding=control.test_mode==RC_TEST_SLIDE_HOLD_A || control.test_mode==RC_TEST_SLIDE_HOLD_B;
    if(holding || control.test_mode==RC_TEST_SLIDE_A || control.test_mode==RC_TEST_SLIDE_B) {
        slide_hz=holding && control.test_value<200u?control.test_value:200u;
        slide_at=now;
        if(!slide_axis_begin(control.test_mode==RC_TEST_SLIDE_A || control.test_mode==RC_TEST_SLIDE_HOLD_A,
                             holding?0:control.test_value,slide_hz)) {control.test_mode=RC_TEST_IDLE;return;}
    }
    applied_test=control.test_mode;
}
#endif

#if ROBOT_WIRING_PROFILE == 2 && ROBOT_WHEEL_MODE
static int16_t wheel_cps[4];
static uint8_t wheel_fault;
#if ROBOT_WHEEL_MODE == 2
#include "rc_wheel_reset.h"
static uint32_t wheels_quiet_at;
static uint16_t wheel_reset_ack;
static int16_t wheel_pwm[4];
static rc_wheel_pid_t wheel_pid[4];
static const rc_wheel_pid_config_t wheel_config={ROBOT_WHEEL_FULL_SCALE_CPS,0.6f,1.1f,0.25f};
#endif

#if ROBOT_HAS_UPPER_ACTUATORS && ROBOT_WHEEL_MODE == 2
#define TREE_SINGLE 1
#include "single_tree.h"
#endif

static void wheel_feedback(uint32_t now) {
    static uint32_t sampled_at;
    const uint32_t elapsed=now-sampled_at;
#if ROBOT_WHEEL_MODE == 2
    for(unsigned i=0;i<4;++i) {
        if(!control.output[motor_sides[i]]) {
            wheel_pwm[i]=0;
            wheel_pid[i]=(rc_wheel_pid_t){0};
        }
    }
#endif
    if(elapsed<RC_WHEEL_WINDOW_MS) return;
    sampled_at=now;
    const uint8_t overflow=wheel_encoder_sample(wheel_cps,elapsed);
#if ROBOT_WHEEL_MODE == 2
#ifdef TREE_SINGLE
    tree_edges(now,elapsed,overflow);
    if(overflow || elapsed>RC_WHEEL_MAX_SAMPLE_MS || wheel_cps[0] || wheel_cps[1] || wheel_cps[2] || wheel_cps[3])
        wheels_quiet_at=0;
    else if(!wheels_quiet_at)wheels_quiet_at=now;
#endif
    if(!control.armed || control.estop) return;
#ifdef TREE_SINGLE
    if(tree_demo_openloop()){
        for(unsigned i=0;i<4;i++)
            wheel_pwm[i]=(MOTOR_ENABLE_MASK&(1u<<i))?control.output[motor_sides[i]]:0;
        return;
    }
#endif
    for(unsigned i=0;i<4;++i) {
        int16_t request=control.output[motor_sides[i]];
        if(!(MOTOR_ENABLE_MASK&(1u<<i)) || !request) continue;
        if((overflow&(1u<<i)) || elapsed>RC_WHEEL_MAX_SAMPLE_MS ||
           !rc_wheel_pid_step(&wheel_pid[i],&wheel_config,request,wheel_cps[i],
                              (uint16_t)elapsed,&wheel_pwm[i])) wheel_fault|=(uint8_t)(1u<<i);
    }
    if(wheel_fault) {
        rc_control_stop(&control,now);
#ifdef TREE_SINGLE
        if(tree_active())tree_abort(T_WHEEL,now);
#endif
    }
#else
    wheel_fault=overflow;
#endif
}
#endif

static void outputs(void) {
    unsigned i;
#if ROBOT_HAS_UPPER_ACTUATORS
    /* Confirmed by the module owner: HIGH=ON, LOW=OFF. */
    uint8_t mask=control.armed && !control.estop?control.upper_output:0;
    if(spray.pump && !control.estop) mask=RC_UPPER_PUMP;
#ifdef TREE_MIXER
    mask=(mask&RC_UPPER_PUMP) | (mixer.on && !control.estop ? RC_UPPER_MIXER:0u);
#endif
    HAL_GPIO_WritePin(ROBOT_IRF1_PORT,ROBOT_IRF1_PIN,(mask&RC_UPPER_MIXER)?GPIO_PIN_SET:GPIO_PIN_RESET);
    HAL_GPIO_WritePin(ROBOT_IRF2_PORT,ROBOT_IRF2_PIN,(mask&RC_UPPER_PUMP)?GPIO_PIN_SET:GPIO_PIN_RESET);
    HAL_GPIO_WritePin(ROBOT_IRF3_PORT,ROBOT_IRF3_PIN,GPIO_PIN_RESET);
    HAL_GPIO_WritePin(ROBOT_IRF4_PORT,ROBOT_IRF4_PIN,GPIO_PIN_RESET);
#endif
    for(i=0;i<4;i++) {
        const int command=control.output[motor_sides[i]];
        int value=command*signs[i];
#if ROBOT_WIRING_PROFILE == 2 && ROBOT_WHEEL_MODE == 2
        value=command*wheel_pwm[i]>0?wheel_pwm[i]*signs[i]:0;
#endif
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
    __HAL_RCC_TIM8_CLK_ENABLE();TIM8->BDTR&=~TIM_BDTR_MOE;TIM8->CR1=0;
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
void SysTick_Handler(void) {
    HAL_IncTick();
#if ROBOT_HAS_UPPER_ACTUATORS
    slide_limit_poll(HAL_GetTick());
#endif
}
void HardFault_Handler(void) {fatal();}
void MemManage_Handler(void) {fatal();}
void BusFault_Handler(void) {fatal();}
void UsageFault_Handler(void) {fatal();}

#ifdef TREE_STM32_SLOT
static bool handle_iap(const rc_frame_t *frame) {
    if(frame->type==STM32_IAP_ENTER) {
        if(iap_confirmed && frame->left==STM32_OTA_ENTER_KEY && frame->right==STM32_OTA_VERSION &&
           !control.armed && !control.estop && !control.output[0] && !control.output[1] &&
#ifdef TREE_MIXER
           !mixer.on &&
#endif
           !control.upper_output && !control.test_mode && !servo_uart_active && !applied_test &&
           (spray.state==SPRAY_OFF || spray.state==SPRAY_FAULT ||
            (spray_calibrating(&spray) && !spray.slide_delta && !spray.servo_pending && !spray.hold_mode))) {
            volatile uint32_t *handoff=(volatile uint32_t *)STM32_OTA_REQUEST_ADDRESS;
            handoff[0]=STM32_OTA_TRY_KEY;
            handoff[1]=~STM32_OTA_TRY_KEY;
            __DSB();
            NVIC_SystemReset();
        }
        return true;
    }
    if(frame->type==STM32_IAP_CONFIRM) {
        if(!iap_confirmed && frame->seq==iap_generation && frame->left==STM32_OTA_ENTER_KEY &&
           frame->right==STM32_OTA_VERSION && HAL_FLASH_Unlock()==HAL_OK) {
            uint32_t address=TREE_STM32_SLOT+STM32_APP_MAX+20;
            HAL_StatusTypeDef status=HAL_FLASH_Program(FLASH_TYPEPROGRAM_WORD,address,0);
            FLASH_FlushCaches();
            iap_confirmed=status==HAL_OK && *(const volatile uint32_t *)address==0;
            HAL_FLASH_Lock();
        }
        return true;
    }
    return !iap_confirmed && frame->type!=RC_STOP;
}
#endif

void robot_control_poll(void) {
        static uint32_t last_status;
        uint8_t raw[RC_FRAME_SIZE];rc_frame_t frame;
        uint32_t now=HAL_GetTick();unsigned budget=64;
#ifdef TREE_MIXER
        const bool was_stopped=control.estop;
#endif
        rc_control_estop(&control,HAL_GPIO_ReadPin(ROBOT_STOP_PORT,ROBOT_STOP_PIN)==GPIO_PIN_RESET,now);
#ifdef TREE_MIXER
        if(control.estop && (!was_stopped || mixer.on)) mixer_update(&mixer,false);
#endif
        if(rx_fault) {
            __disable_irq();tail=head;rx_fault=0;__enable_irq();
            parser.used=0;rc_control_stop(&control,now);
#ifdef TREE_SINGLE
            if(tree_active())tree_abort(T_LINK,now);
#endif
#if ROBOT_HAS_UPPER_ACTUATORS
            spray.hold_mode=0;
#endif
        }
#if ROBOT_HAS_UPPER_ACTUATORS
        spray_guard(&spray,&spray_io,control.estop,now);
#endif
        while(tail!=head && budget--) {
            uint8_t byte=rx[tail];tail=(uint8_t)((tail+1u)&127u);
            if(rc_feed(&parser,byte,&frame)) {
#if !ROBOT_HAS_UPPER_ACTUATORS
                if(frame.type==RC_UPPER || frame.type==RC_ACTUATOR) continue;
#endif
#ifdef TREE_STM32_SLOT
                if(handle_iap(&frame)) continue;
#endif
#ifdef TREE_MIXER
                if(frame.type==RC_MIXER_SET) {
                    mixer_set(&mixer,frame.left,frame.right,control.estop);
                    continue;
                }
                if(frame.type==RC_UPPER && frame.left>=0 && frame.left<=3)
                    frame.left &= RC_UPPER_PUMP;
#endif
#if ROBOT_HAS_UPPER_ACTUATORS
#ifdef TREE_SINGLE
                if(frame.type==RC_WHEEL_RESET){
                    if(!frame.left && !frame.right &&
                       rc_wheel_fault_reset(&control,wheels_quiet_at && now-wheels_quiet_at>=300u,
                         tree_active() || applied_test || spray.pump || spray.slide_delta || spray.servo_pending ||
                         (spray.state!=SPRAY_OFF && spray.state!=SPRAY_FAULT) || slide_pulses.active || servo_uart_active,
                         &wheel_fault,wheel_pid,wheel_pwm))
                        wheel_reset_ack=frame.seq;
                    continue;
                }
                if(frame.type>=RC_DEMO_EXIT && frame.type<=RC_DEMO_APPROACH){
                    tree_demo_config(&frame,now);continue;
                }
                if(tree_active()) {tree_receive(&frame,now);continue;}
                if(frame.type==RC_TREE_JOB || frame.type==RC_TREE_DEMO_JOB || frame.type==RC_DEMO_JOB || frame.type==RC_DEMO_PREPARE || (frame.type==RC_SPRAY && (frame.left==RC_TREE_DRY || frame.left==RC_TREE_WET))){
                    if(!control.estop && !control.armed && !control.test_mode && !applied_test &&
                       spray.state==SPRAY_CALIBRATE && (int16_t)(frame.seq-spray.last_command)>0)
                        tree_begin(&frame,now);
                    continue;
                }
#endif
                if(frame.type==RC_SPRAY) {
                    if(!control.estop && !control.armed && !control.test_mode && !applied_test){
                        spray_command(&spray,&spray_io,&frame,servo_position,now);
#ifdef TREE_SINGLE
                        /* A newly acknowledged bench session supersedes a past job. */
                        if(frame.left==RC_SPRAY_ENTER && spray.last_command==frame.seq &&
                           spray.result==RC_SPRAY_OK && !tree_active())tree=(struct tree_session){.phase=IDLE};
#endif
                    }
                    continue;
                }
                if(spray.state!=SPRAY_OFF) {
                    if(frame.type==RC_STOP) {
                        if(frame.left==SPRAY_STOP_OPERATOR)
                            spray_stop(&spray,&spray_io,SPRAY_STOP_OPERATOR);
                    }
                    else continue;
                }
#endif
#if ROBOT_WIRING_PROFILE == 2 && ROBOT_WHEEL_MODE == 2
                if(rc_control_command(&control,&frame,now) && frame.type==RC_ARM) {
                    wheel_fault=0;
                    for(unsigned i=0;i<4;++i) {
                        wheel_pid[i]=(rc_wheel_pid_t){0};
                        wheel_pwm[i]=0;
                    }
                }
#else
                rc_control_command(&control,&frame,now);
#endif
            }
        }
        rc_control_tick(&control,now);
#if ROBOT_HAS_UPPER_ACTUATORS
#ifdef TREE_SINGLE
        if(tree_active())tree_tick(now);
        else
#endif
        if(spray.state==SPRAY_OFF) test_outputs(now);
        else spray_tick(&spray,&spray_io,control.estop,now);
#endif
#if ROBOT_WIRING_PROFILE == 2 && ROBOT_WHEEL_MODE
        wheel_feedback(now);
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
#ifdef TREE_STM32_SLOT
            frame.type=STM32_IAP_STATUS;frame.seq=iap_generation;
            frame.left=TREE_STM32_SLOT==STM32_SLOT_A?1:2;
            frame.right=(STM32_OTA_VERSION<<8)|(iap_confirmed?1:0);
            rc_encode(raw,&frame);(void)uart_send_frame(raw);
#endif
            frame.type=RC_STATUS_DRIVE_LIMIT;frame.seq=control.last_seq;
            frame.left=RC_MAX_DUTY;frame.right=0;
            rc_encode(raw,&frame);(void)uart_send_frame(raw);
            frame.type=RC_STATUS_UPPER;frame.seq=control.upper_seq;
            frame.left=spray.pump?RC_UPPER_PUMP:control.upper_output;frame.right=RC_UPPER_STATUS_TAG;
            rc_encode(raw,&frame);
            if(!uart_send_frame(raw)) {
                rc_control_stop(&control,now);
                spray.hold_mode=0;
                outputs();
                test_outputs(now);
            }
            frame.type=RC_STATUS_ACTUATOR;frame.seq=control.test_seq;
            frame.left=applied_test;
            frame.right=RC_TEST_TAG|RC_TEST_SERVO_READY|RC_TEST_SLIDE_READY|RC_TEST_SLIDE_HOLD_READY;
            rc_encode(raw,&frame);(void)uart_send_frame(raw);
            frame.type=RC_STATUS_UPPER_GPIO;frame.seq=control.upper_seq;
            frame.left=((ROBOT_IRF1_PORT->ODR&ROBOT_IRF1_PIN)?RC_UPPER_MIXER:0u) |
                       ((ROBOT_IRF2_PORT->ODR&ROBOT_IRF2_PIN)?RC_UPPER_PUMP:0u);
#ifdef TREE_MIXER
            frame.left|=RC_MIXER_CAP;
            frame.seq=mixer.rev;
#endif
            frame.right=(HAL_GPIO_ReadPin(ROBOT_IRF1_PORT,ROBOT_IRF1_PIN)?RC_UPPER_MIXER:0u) |
                        (HAL_GPIO_ReadPin(ROBOT_IRF2_PORT,ROBOT_IRF2_PIN)?RC_UPPER_PUMP:0u);
            rc_encode(raw,&frame);(void)uart_send_frame(raw);
#endif
#ifdef TREE_F407_UVC
            uint16_t attempts, acks;
            frame.type=RC_STATUS_CAMERA;
            frame.right=(int16_t)camera_f407_diag(&attempts,&acks);
            frame.seq=attempts;frame.left=(int16_t)acks;
            rc_encode(raw,&frame);(void)uart_send_frame(raw);
#endif
        }
#if ROBOT_HAS_UPPER_ACTUATORS
        static uint32_t last_spray_report,last_spray_cal,last_spray_cfg;
        if(now-last_spray_cfg>=170u) {
            frame.type=RC_STATUS_SPRAY_CONFIG;
            frame.seq=0;
            frame.left=RC_SPRAY_CFG_LIMITS;
#ifdef TREE_STM32_SLOT
            frame.left|=RC_SPRAY_CFG_AUTONOMOUS;
#endif
            if(spray_saved(&spray)) frame.left|=RC_SPRAY_CFG_STORED;
            if(spray_slide_saved(&spray)) {
                frame.left|=RC_SPRAY_CFG_SLIDE_STORED;
                if(!spray.low_set) frame.left|=RC_SPRAY_CFG_NEEDS_LOW;
            }
            if(spray.hold_mode) frame.left|=RC_SPRAY_CFG_HOLDING;
            if(spray_ready(&spray)) frame.left|=RC_SPRAY_CFG_READY;
            frame.right=0;
            rc_encode(raw,&frame);
            if(uart_send_frame(raw)) last_spray_cfg=now;
        }
        if(now-last_spray_cal>=170u) {
            frame.type=RC_STATUS_SPRAY_CAL;
            frame.seq=spray.jog_hz;
            const int32_t span=(spray.state==SPRAY_OFF || spray.state==SPRAY_FAULT) && spray_slide_saved(&spray)?spray.stored.travel:spray.high;
            frame.left=(int16_t)(uint16_t)span;
            frame.right=(int16_t)((uint32_t)span>>16);
            rc_encode(raw,&frame);
            if(uart_send_frame(raw)) last_spray_cal=now;
        }
        static uint32_t last_limits,last_range;
        if(now-last_limits>=110u) {
            frame.type=RC_STATUS_SLIDE_LIMITS;frame.seq=0;
            frame.left=(int16_t)slide_limit_flags();frame.right=RC_LIMIT_STATUS_TAG;
            rc_encode(raw,&frame);if(uart_send_frame(raw)) last_limits=now;
        }
        if(now-last_range>=190u) {
            const bool stored=(spray.state==SPRAY_OFF || spray.state==SPRAY_FAULT) && spray_slide_saved(&spray);
            const uint8_t percent=stored?spray.stored.work_percent:spray.work_percent;
            const uint32_t end=stored?(uint32_t)spray.stored.travel*(percent?percent:100u)/100u:(uint32_t)spray_work_end(&spray);
            frame.type=RC_STATUS_SPRAY_RANGE;frame.seq=percent?percent:100;
            frame.left=(int16_t)(uint16_t)end;frame.right=(int16_t)(end>>16);
            rc_encode(raw,&frame);if(uart_send_frame(raw)) last_range=now;
        }
        if(now-last_spray_report>=100u) {
            frame.type=RC_STATUS_SPRAY;frame.seq=spray.last_command;
            frame.left=(int16_t)spray_flags(now);
            frame.right=(int16_t)(((uint16_t)spray.reason<<8)|spray.result);
            rc_encode(raw,&frame);
            if(uart_send_frame(raw)) {
                last_spray_report=now;
                const uint32_t position=(uint32_t)spray.position;
                frame.type=RC_STATUS_SPRAY_POSITION;
                frame.left=(int16_t)(uint16_t)position;frame.right=(int16_t)(position>>16);
                rc_encode(raw,&frame);(void)uart_send_frame(raw);
            }
        }
#endif
#if ROBOT_WIRING_PROFILE == 2 && ROBOT_WHEEL_MODE
        static uint32_t last_wheels;
        static uint8_t next_wheels;
        if(now-last_wheels>=90u) {
            frame.seq=0;
            if(next_wheels<2) {
                const unsigned first=2u*next_wheels;
                frame.type=next_wheels?RC_STATUS_ENCODER_34:RC_STATUS_ENCODER_12;
                frame.left=wheel_cps[first];frame.right=wheel_cps[first+1];
            } else {
                frame.type=RC_STATUS_ENCODER_MODE;
#if ROBOT_WHEEL_MODE == 2
                frame.seq=wheel_reset_ack;
#endif
                frame.left=ROBOT_WHEEL_MODE;frame.right=wheel_fault;
            }
            rc_encode(raw,&frame);
            if(uart_send_frame(raw)) {
                last_wheels=now;
                next_wheels=(uint8_t)((next_wheels+1u)%3u);
            }
        }
#elif ROBOT_WIRING_PROFILE == 2
        static uint32_t last_wheel_mode;
        if(now-last_wheel_mode>=300u) {
            frame.type=RC_STATUS_ENCODER_MODE;frame.seq=0;
            frame.left=RC_WHEEL_OFF;frame.right=0;
            rc_encode(raw,&frame);
            if(uart_send_frame(raw)) last_wheel_mode=now;
        }
#endif
        HAL_GPIO_WritePin(GPIOF,GPIO_PIN_9,control.armed?GPIO_PIN_RESET:GPIO_PIN_SET);
        HAL_GPIO_WritePin(GPIOF,GPIO_PIN_10,(now/500u)&1u?GPIO_PIN_RESET:GPIO_PIN_SET);
#ifdef TREE_SINGLE
        static uint32_t last_tree,last_profile;
        if(now-last_profile>=240u) {
            frame.type=RC_STATUS_TREE_PROFILE;
            frame.seq=tree_active()?spray.hz:0;
            frame.left=(int16_t)spray.stored.opened;frame.right=(int16_t)spray.stored.closed;
            rc_encode(raw,&frame);
            if(uart_send_frame(raw))last_profile=now;
        }
        if(now-last_tree>=150u) {
            frame.type=RC_STATUS_TREE;frame.seq=roll_sum;
            frame.left=(int16_t)(tree.phase | (tree.error<<8));frame.right=(int16_t)tree_mm();
            rc_encode(raw,&frame);
            if(uart_send_frame(raw))last_tree=now;
        }
#endif
        tof_tick(now);
        { unsigned index;int16_t mm,status;uint16_t seq;
          if(tof_report(now,&index,&mm,&status,&seq)) {
#ifdef TREE_SINGLE
            tree_read(index,mm,status,seq,now);
#endif
            frame.type=(uint8_t)(0x90u+index);frame.seq=seq;frame.left=mm;frame.right=status;
            rc_encode(raw,&frame);(void)uart_send_frame(raw);
          }
        }
#ifdef TREE_STM32_SLOT
        if(!iap_confirmed && now-iap_started>=12000u) NVIC_SystemReset();
#endif
#if ROBOT_HAS_UPPER_ACTUATORS
        static uint32_t last_servo_report;
        if(now-last_servo_report>=250u) {
            const uint16_t completed=servo_tx_count;
            const uint16_t position=servo_last_sent;
            if(completed==servo_tx_count) {
                frame.type=RC_STATUS_SERVO_TX;frame.seq=completed;frame.left=position;frame.right=0;
                rc_encode(raw,&frame);
                if(uart_send_frame(raw)) last_servo_report=now;
            }
        }
#endif
        HAL_IWDG_Refresh(&watchdog);
}

int main(void) {
#ifdef TREE_STM32_SLOT
    SCB->VTOR=TREE_STM32_SLOT;
    __DSB();__ISB();
    const stm32_ota_footer_t *meta=(const stm32_ota_footer_t *)(TREE_STM32_SLOT+STM32_APP_MAX);
    iap_confirmed=meta->confirmed==0;
    iap_generation=(uint16_t)meta->generation;
#endif
#ifdef TREE_MIXER
    const uint32_t flags=RCC->CSR;
    __HAL_RCC_CLEAR_RESET_FLAGS();
    bool power_on=(flags&RCC_CSR_PORRSTF) &&
        !(flags&(RCC_CSR_SFTRSTF|RCC_CSR_WWDGRSTF|RCC_CSR_IWDGRSTF));
#ifdef TREE_STM32_SLOT
    mixer_init(&mixer,power_on,iap_confirmed);
#else
    mixer_init(&mixer,power_on,true);
#endif
#endif
    HAL_Init();
#ifdef TREE_STM32_SLOT
    iap_started=HAL_GetTick();
#endif
    clock_init();gpio_init();pwm_init();uart_init();
#if ROBOT_HAS_UPPER_ACTUATORS
    test_init();
    spray_flash_load(&spray.stored);
#endif
    rc_control_init(&control,HAL_GetTick());
#if ROBOT_WIRING_PROFILE == 2 && ROBOT_WHEEL_MODE
    wheel_encoder_init();
#endif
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

