#ifndef SLIDE_AXIS_H
#define SLIDE_AXIS_H
#include "rc_slide_limits.h"
#include "rc_slide_pulses.h"
static rc_slide_limits_t slide_limits;
static volatile rc_slide_pulses_t slide_pulses;
static bool slide_limits_ready;

static uint8_t slide_raw_limits(void) {
    return (HAL_GPIO_ReadPin(ROBOT_LIMIT_LOW_PORT,ROBOT_LIMIT_LOW_PIN)?1u:0u)|
           (HAL_GPIO_ReadPin(ROBOT_LIMIT_HIGH_PORT,ROBOT_LIMIT_HIGH_PIN)?2u:0u);
}
static void slide_axis_halt(bool limit) {
    /* Called with interrupts masked, or from same-priority TIM8/EXTI handlers. */
    TIM8->CR1&=~TIM_CR1_CEN;
    const uint32_t status=TIM8->SR,counter=TIM8->CNT;
    TIM8->CCMR1=TIM_OCMODE_FORCED_INACTIVE;
    TIM8->DIER=0;TIM8->SR=0;
    rc_slide_pulses_t p=slide_pulses;
    rc_slide_pulses_halt(&p,(status&TIM_SR_UIF)!=0,counter>=TIM8->CCR1,limit);
    slide_pulses=p;
}
static void slide_limit_poll(uint32_t now) {
    if(!slide_limits_ready) return;
    const uint32_t mask=__get_PRIMASK();__disable_irq();
    rc_slide_limits_sample(&slide_limits,slide_raw_limits(),now);
    if(slide_pulses.active && rc_slide_limits_blocked(rc_slide_limits_flags(&slide_limits),!slide_pulses.direction_a))
        slide_axis_halt(true);
    __set_PRIMASK(mask);
}
void EXTI4_IRQHandler(void) {
    __HAL_GPIO_EXTI_CLEAR_IT(ROBOT_LIMIT_HIGH_PIN);
    slide_limit_poll(HAL_GetTick());
}
void EXTI9_5_IRQHandler(void) {
    __HAL_GPIO_EXTI_CLEAR_IT(ROBOT_LIMIT_LOW_PIN);
    slide_limit_poll(HAL_GetTick());
}
void TIM8_UP_TIM13_IRQHandler(void) {
    if(!(TIM8->SR&TIM_SR_UIF)) return;
    TIM8->SR=~TIM_SR_UIF;
    rc_slide_pulses_t p=slide_pulses;
    const bool done=rc_slide_pulses_period(&p);
    slide_pulses=p;
    if(done) {TIM8->CR1&=~TIM_CR1_CEN;TIM8->CCMR1=TIM_OCMODE_FORCED_INACTIVE;TIM8->DIER=0;}
    else slide_limit_poll(HAL_GetTick());
}
static uint16_t slide_limit_flags(void) {
    slide_limit_poll(HAL_GetTick());
    return rc_slide_limits_flags(&slide_limits);
}
static uint16_t slide_completed(void) {return (uint16_t)slide_pulses.emitted;}
static bool slide_axis_begin(bool direction_a,uint16_t count,uint16_t hz) {
    const uint32_t mask=__get_PRIMASK();__disable_irq();
    slide_limit_poll(HAL_GetTick());
    if(slide_pulses.active || !hz || rc_slide_limits_blocked(rc_slide_limits_flags(&slide_limits),!direction_a)) {
        __set_PRIMASK(mask);return false;
    }
    TIM8->CR1=TIM_CR1_ARPE;TIM8->DIER=0;TIM8->RCR=0;
    HAL_GPIO_WritePin(ROBOT_STEP_DIRECTION_PORT,ROBOT_STEP_DIRECTION_PIN,
                      direction_a?GPIO_PIN_SET:GPIO_PIN_RESET);
    const uint32_t ticks=(1000000u+hz-1u)/hz;
    TIM8->ARR=ticks-1u;TIM8->CCR1=ticks/2u;
    TIM8->CCMR1=TIM_OCMODE_PWM2|TIM_CCMR1_OC1PE;
    TIM8->EGR=TIM_EGR_UG;TIM8->SR=0;
    NVIC_ClearPendingIRQ(TIM8_UP_TIM13_IRQn);
    rc_slide_pulses_t p;rc_slide_pulses_begin(&p,direction_a,count);slide_pulses=p;
    TIM8->DIER=TIM_DIER_UIE;TIM8->CR1|=TIM_CR1_CEN;
    __set_PRIMASK(mask);return true;
}
static void slide_limit_init(void) {
    GPIO_InitTypeDef g={0};
    g.Mode=GPIO_MODE_IT_RISING_FALLING;g.Pull=GPIO_PULLUP;
    g.Pin=ROBOT_LIMIT_LOW_PIN;HAL_GPIO_Init(ROBOT_LIMIT_LOW_PORT,&g);
    g.Pin=ROBOT_LIMIT_HIGH_PIN;HAL_GPIO_Init(ROBOT_LIMIT_HIGH_PORT,&g);
    __HAL_GPIO_EXTI_CLEAR_IT(ROBOT_LIMIT_LOW_PIN|ROBOT_LIMIT_HIGH_PIN);
    /* Equal priorities prevent a partially updated pulse count being preempted.
     * The ISR is a few register operations; USB cannot delay a limit IRQ. */
    HAL_NVIC_SetPriority(TIM8_UP_TIM13_IRQn,0,0);HAL_NVIC_EnableIRQ(TIM8_UP_TIM13_IRQn);
    HAL_NVIC_SetPriority(EXTI4_IRQn,0,0);HAL_NVIC_EnableIRQ(EXTI4_IRQn);
    HAL_NVIC_SetPriority(EXTI9_5_IRQn,0,0);HAL_NVIC_EnableIRQ(EXTI9_5_IRQn);
    slide_limits_ready=true;slide_limit_poll(HAL_GetTick());
}
#endif
