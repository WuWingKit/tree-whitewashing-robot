#ifndef TREE_STM32_OTA_H
#define TREE_STM32_OTA_H
#include <stdint.h>

#define STM32_SLOT_A 0x08020000u
#define STM32_SLOT_B 0x08040000u
#define STM32_SLOT_SIZE 0x20000u
#define STM32_OTA_FOOTER_SIZE 32u
#define STM32_APP_MAX (STM32_SLOT_SIZE - STM32_OTA_FOOTER_SIZE)
#define STM32_OTA_MAGIC 0x3141544fu
#define STM32_OTA_ENTER_KEY 0x4252
#define STM32_OTA_TRY_KEY 0x544F4231u
#define STM32_OTA_REQUEST_ADDRESS 0x2001fff0u
#define STM32_OTA_EMPTY 0xffffffffu
#define STM32_OTA_VERSION 1u
#define STM32_OTA_HEADER_SIZE 24u
#define STM32_OTA_PACKAGE_MAGIC "TRSTM42\0"

enum {
    STM32_IAP_ENTER=0x60, STM32_IAP_HELLO=0x61, STM32_IAP_BEGIN=0x62,
    STM32_IAP_DATA=0x63, STM32_IAP_COMMIT=0x64, STM32_IAP_BOOT=0x65,
    STM32_IAP_ACK=0x67, STM32_IAP_STATUS=0x88, STM32_IAP_CONFIRM=0x66
};

/* Program magic last. Attempt and confirm are separate one-way Flash writes. */
typedef struct {
    uint32_t magic, length, digest, generation, attempted, confirmed;
} stm32_ota_footer_t;

static inline uint32_t stm32_ota_slot(unsigned id) {
    return id==1 ? STM32_SLOT_A : STM32_SLOT_B;
}

static inline uint32_t stm32_ota_crc32(const uint8_t *data, uint32_t size) {
    uint32_t crc=0xffffffffu;
    for(uint32_t i=0;i<size;++i) {
        crc^=data[i];
        for(unsigned b=0;b<8;++b) crc=(crc>>1)^((0u-(crc&1u))&0xedb88320u);
    }
    return ~crc;
}

static inline int stm32_ota_vectors_valid(uint32_t slot,uint32_t length,uint32_t sp,uint32_t pc) {
    return length>=1024 && length<=STM32_APP_MAX && !(length&3u) &&
           sp>0x20000000u && sp<=0x20020000u && !(sp&7u) &&
           (pc&1u) && pc>=slot && pc<slot+length;
}
#endif
