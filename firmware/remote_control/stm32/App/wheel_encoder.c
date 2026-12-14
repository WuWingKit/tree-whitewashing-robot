#include "robot_pinmap.h"
#include "board_config.h"
#if ROBOT_WIRING_PROFILE == 2 && ROBOT_WHEEL_MODE
#include "stm32f4xx_hal.h"
#include "wheel_encoder.h"

/* A: PA6/PA7/PB0/PB1 -> TIM3 CH1--4. B: PF6/PF7/PF8/PF11. */
static const uint16_t phase_b[]={GPIO_PIN_6,GPIO_PIN_7,GPIO_PIN_8,GPIO_PIN_11};
static const int8_t phase_sign[]=ROBOT_ENCODER_SIGN;
static volatile int32_t edges[4];
static volatile uint8_t overcapture;
static volatile uint32_t *const captures[]={&TIM3->CCR1,&TIM3->CCR2,&TIM3->CCR3,&TIM3->CCR4};

void wheel_encoder_init(void) {
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_GPIOF_CLK_ENABLE();
    __HAL_RCC_TIM3_CLK_ENABLE();
    GPIO_InitTypeDef pins={0};
    pins.Mode=GPIO_MODE_INPUT;
    pins.Pull=GPIO_NOPULL;
    pins.Pin=GPIO_PIN_6|GPIO_PIN_7|GPIO_PIN_8|GPIO_PIN_11;
    HAL_GPIO_Init(GPIOF,&pins);
    pins.Mode=GPIO_MODE_AF_PP;
    pins.Alternate=GPIO_AF2_TIM3;
    pins.Pin=GPIO_PIN_6|GPIO_PIN_7;
    HAL_GPIO_Init(GPIOA,&pins);
    pins.Pin=GPIO_PIN_0|GPIO_PIN_1;
    HAL_GPIO_Init(GPIOB,&pins);

    TIM3->CR1=0;
    TIM3->PSC=0;
    TIM3->ARR=65535;
    /* Direct TI inputs, each with the same digital input filter. */
    TIM3->CCMR1=TIM_CCMR1_CC1S_0|TIM_CCMR1_CC2S_0|(0x7u<<4)|(0x7u<<12);
    TIM3->CCMR2=TIM_CCMR2_CC3S_0|TIM_CCMR2_CC4S_0|(0x7u<<4)|(0x7u<<12);
    TIM3->CCER=TIM_CCER_CC1E|TIM_CCER_CC1P|TIM_CCER_CC2E|TIM_CCER_CC2P|
               TIM_CCER_CC3E|TIM_CCER_CC3P|TIM_CCER_CC4E|TIM_CCER_CC4P;
    TIM3->EGR=TIM_EGR_UG;
    TIM3->SR=0;
    TIM3->DIER=TIM_DIER_CC1IE|TIM_DIER_CC2IE|TIM_DIER_CC3IE|TIM_DIER_CC4IE;
    HAL_NVIC_SetPriority(TIM3_IRQn,1,0);
    HAL_NVIC_EnableIRQ(TIM3_IRQn);
    TIM3->CR1=TIM_CR1_CEN;
}

void TIM3_IRQHandler(void) {
    const uint32_t status=TIM3->SR;
    const uint32_t phase=GPIOF->IDR;
    for(unsigned i=0;i<4;++i) {
        if(status&(TIM_SR_CC1IF<<i)) {
            (void)*captures[i]; /* Reading CCR clears that channel's CCxIF. */
            edges[i]+=(phase&phase_b[i])?phase_sign[i]:-phase_sign[i];
        }
    }
    const uint32_t overflow=(status|TIM3->SR)&(TIM_SR_CC1OF|TIM_SR_CC2OF|TIM_SR_CC3OF|TIM_SR_CC4OF);
    if(overflow) {
        overcapture|=(uint8_t)(overflow>>TIM_SR_CC1OF_Pos);
        TIM3->SR=~overflow;
    }
}

static int32_t sample_edges[4];
int32_t wheel_last_edges(unsigned wheel) {return sample_edges[wheel];}

uint8_t wheel_encoder_sample(int16_t cps[4],uint32_t elapsed) {
    int32_t delta[4];
    const uint32_t state=__get_PRIMASK();
    __disable_irq();
    for(unsigned i=0;i<4;++i) {delta[i]=edges[i];edges[i]=0;}
    uint8_t overflow=overcapture;
    overcapture=0;
    __set_PRIMASK(state);
    for(unsigned i=0;i<4;++i) {
        sample_edges[i]=delta[i];
        int64_t speed=(int64_t)delta[i]*1000/elapsed;
        if(speed>32767 || speed<-32767) {
            overflow|=(uint8_t)(1u<<i);
            speed=speed>0?32767:-32767;
        }
        cps[i]=(int16_t)speed;
    }
    return overflow;
}
#endif
