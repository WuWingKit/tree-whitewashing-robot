#include "stm32f4xx_hal.h"
#include "robot_pinmap.h"
#include "rc_protocol.h"
#include "stm32_ota.h"
#include <stdbool.h>

static const stm32_ota_footer_t *footer(unsigned slot) {
    return (const stm32_ota_footer_t *)(stm32_ota_slot(slot)+STM32_APP_MAX);
}

static bool slot_valid(unsigned slot) {
    const uint32_t base=stm32_ota_slot(slot);
    const uint32_t *vectors=(const uint32_t *)base;
    const stm32_ota_footer_t *meta=footer(slot);
    return meta->magic==STM32_OTA_MAGIC && meta->generation>0 && meta->generation<65535u &&
           stm32_ota_vectors_valid(base,meta->length,vectors[0],vectors[1]) &&
           meta->digest==stm32_ota_crc32((const uint8_t *)base,meta->length);
}

static bool program_word(uint32_t address,uint32_t value) {
    if(*(const uint32_t *)address==value) return true;
    return HAL_FLASH_Program(FLASH_TYPEPROGRAM_WORD,address,value)==HAL_OK &&
           *(const uint32_t *)address==value;
}

static void safe_pins(void) {
    GPIO_InitTypeDef gpio={0};
    __HAL_RCC_GPIOA_CLK_ENABLE();__HAL_RCC_GPIOB_CLK_ENABLE();__HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_GPIOD_CLK_ENABLE();__HAL_RCC_GPIOE_CLK_ENABLE();__HAL_RCC_GPIOG_CLK_ENABLE();
    gpio.Mode=GPIO_MODE_OUTPUT_PP;gpio.Pull=GPIO_PULLDOWN;
#define OFF(name) do { \
    HAL_GPIO_WritePin(name##_PORT,name##_PIN,GPIO_PIN_RESET); \
    gpio.Pin=name##_PIN;HAL_GPIO_Init(name##_PORT,&gpio); \
} while(0)
    OFF(ROBOT_MOTOR1_PWM);OFF(ROBOT_MOTOR1_IN1);OFF(ROBOT_MOTOR1_IN2);
    OFF(ROBOT_MOTOR2_PWM);OFF(ROBOT_MOTOR2_IN1);OFF(ROBOT_MOTOR2_IN2);
    OFF(ROBOT_MOTOR3_PWM);OFF(ROBOT_MOTOR3_IN1);OFF(ROBOT_MOTOR3_IN2);
    OFF(ROBOT_MOTOR4_PWM);OFF(ROBOT_MOTOR4_IN1);OFF(ROBOT_MOTOR4_IN2);
    OFF(ROBOT_IRF1);OFF(ROBOT_IRF2);OFF(ROBOT_IRF3);OFF(ROBOT_IRF4);
    OFF(ROBOT_STEP_PULSE);OFF(ROBOT_STEP_DIRECTION);OFF(ROBOT_STEP_ENABLE);
#undef OFF
    gpio.Pin=ROBOT_SERVO_PIN;gpio.Mode=GPIO_MODE_INPUT;gpio.Pull=GPIO_PULLUP;
    HAL_GPIO_Init(ROBOT_SERVO_PORT,&gpio);
}

static void uart_init(void) {
    GPIO_InitTypeDef gpio={0};
    __HAL_RCC_USART2_CLK_ENABLE();
    gpio.Pin=ROBOT_STM_UART_TX_PIN|ROBOT_STM_UART_RX_PIN;
    gpio.Mode=GPIO_MODE_AF_PP;gpio.Pull=GPIO_PULLUP;gpio.Alternate=GPIO_AF7_USART2;
    HAL_GPIO_Init(GPIOA,&gpio);
    USART2->BRR=(HAL_RCC_GetPCLK1Freq()+57600u)/115200u;
    USART2->CR1=USART_CR1_UE|USART_CR1_RE|USART_CR1_TE;
}

static void send_frame(uint8_t type,uint16_t seq,int16_t left,int16_t right) {
    const rc_frame_t frame={type,seq,left,right};
    uint8_t data[RC_FRAME_SIZE];
    rc_encode(data,&frame);
    for(unsigned i=0;i<sizeof data;++i) {
        while(!(USART2->SR&USART_SR_TXE)) {}
        USART2->DR=data[i];
    }
}

static bool erase_slot(unsigned id) {
    FLASH_EraseInitTypeDef erase={0};
    uint32_t error=0;
    erase.TypeErase=FLASH_TYPEERASE_SECTORS;
    erase.Sector=id==1 ? FLASH_SECTOR_5 : FLASH_SECTOR_6;
    erase.NbSectors=1;erase.VoltageRange=FLASH_VOLTAGE_RANGE_3;
    return HAL_FLASHEx_Erase(&erase,&error)==HAL_OK;
}

static bool commit_slot(uint32_t base,uint32_t size,uint32_t crc,uint32_t generation) {
    const uint32_t *vectors=(const uint32_t *)base;
    const uint32_t start=base+STM32_APP_MAX;
    return stm32_ota_vectors_valid(base,size,vectors[0],vectors[1]) &&
           stm32_ota_crc32((const uint8_t *)base,size)==crc &&
           program_word(start+4,size) && program_word(start+8,crc) &&
           program_word(start+12,generation) && program_word(start,STM32_OTA_MAGIC);
}

static void update(unsigned active) {
    const unsigned target=active==1 ? 2 : 1;
    const uint32_t base=stm32_ota_slot(target);
    const uint16_t generation=active ? (uint16_t)(footer(active)->generation+1u) : 1;
    uint32_t size=0,offset=0,last=HAL_GetTick(),started=last;
    bool committed=false;
    rc_parser_t parser={0};
    uart_init();
    if(generation==65535u || HAL_FLASH_Unlock()!=HAL_OK) return;
    while(HAL_GetTick()-last<5000u && HAL_GetTick()-started<110000u) {
        uint32_t status=USART2->SR;
        if(!(status&(USART_SR_RXNE|USART_SR_ORE))) continue;
        uint8_t byte=(uint8_t)USART2->DR;
        rc_frame_t frame;
        if(status&USART_SR_ORE) {parser.used=0;continue;}
        if(!rc_feed(&parser,byte,&frame)) continue;
        uint32_t payload=(uint16_t)frame.left|((uint32_t)(uint16_t)frame.right<<16);
        if(frame.type==STM32_IAP_HELLO) {
            send_frame(STM32_IAP_HELLO,generation,target,STM32_OTA_VERSION);
            last=HAL_GetTick();
            continue;
        }
        int16_t ok=0;
        switch(frame.type) {
        case STM32_IAP_BEGIN:
            if(!size && payload>=1024 && payload<=STM32_APP_MAX && !(payload&3u) && erase_slot(target))
                size=payload;
            ok=size && !offset && size==payload;
            break;
        case STM32_IAP_DATA:
            if(size && !committed && offset<size && frame.seq==offset/4u && program_word(base+offset,payload))
                offset+=4;
            if(offset && frame.seq==(offset-4u)/4u)
                ok=*(const uint32_t *)(base+offset-4u)==payload;
            break;
        case STM32_IAP_COMMIT:
            if(!committed && size && offset==size) committed=commit_slot(base,size,payload,generation);
            ok=committed;
            break;
        case STM32_IAP_BOOT:
            if(committed) {
                HAL_FLASH_Lock();
                NVIC_SystemReset();
            }
            break;
        default:
            continue;
        }
        send_frame(STM32_IAP_ACK,frame.seq,frame.type,ok);
        last=HAL_GetTick();
    }
    HAL_FLASH_Lock();
}

__asm void jump_vector(uint32_t stack,uint32_t reset) {
    MSR MSP,r0
    BX r1
}

static void boot_slot(unsigned slot,bool trial) {
    const uint32_t *vectors=(const uint32_t *)stm32_ota_slot(slot);
    if(trial) {
        if(HAL_FLASH_Unlock()!=HAL_OK ||
           !program_word(stm32_ota_slot(slot)+STM32_APP_MAX+16,0)) NVIC_SystemReset();
        HAL_FLASH_Lock();
        IWDG->KR=0xccccu;
        IWDG->KR=0x5555u;
        IWDG->PR=6;IWDG->RLR=999;
        while(IWDG->SR) {}
        IWDG->KR=0xaaaau;
    }
    SysTick->CTRL=0;
    SCB->ICSR=SCB_ICSR_PENDSTCLR_Msk;
    SCB->VTOR=(uint32_t)vectors;
    __DSB();__ISB();
    jump_vector(vectors[0],vectors[1]);
}

void SysTick_Handler(void) {HAL_IncTick();}

int main(void) {
    safe_pins();
    HAL_Init();
    /* The F407 ART data cache must not retain pre-program Flash words. */
    __HAL_FLASH_DATA_CACHE_DISABLE();
    __HAL_FLASH_DATA_CACHE_RESET();
    volatile uint32_t *handoff=(volatile uint32_t *)STM32_OTA_REQUEST_ADDRESS;
    const bool requested=handoff[0]==STM32_OTA_TRY_KEY && handoff[1]==~STM32_OTA_TRY_KEY;
    handoff[0]=handoff[1]=0;
    const bool a=slot_valid(1), b=slot_valid(2);
    const stm32_ota_footer_t *ma=footer(1), *mb=footer(2);
    unsigned stable=a && ma->confirmed==0 ? 1 : 0;
    if(b && mb->confirmed==0 && (!stable || mb->generation>ma->generation)) stable=2;
    if(requested) {
        update(stable);
        NVIC_SystemReset();
    }
    unsigned trial=a && ma->attempted==STM32_OTA_EMPTY && ma->confirmed==STM32_OTA_EMPTY ? 1 : 0;
    if(b && mb->attempted==STM32_OTA_EMPTY && mb->confirmed==STM32_OTA_EMPTY &&
       (!trial || mb->generation>ma->generation)) trial=2;
    if(trial && (!stable || footer(trial)->generation>footer(stable)->generation)) boot_slot(trial,true);
    if(stable) boot_slot(stable,false);
    update(0);
    NVIC_SystemReset();
    return 0;
}
