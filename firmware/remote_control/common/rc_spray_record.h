#ifndef RC_SPRAY_RECORD_H
#define RC_SPRAY_RECORD_H
#include "rc_spray_bench.h"
#define SPRAY_FLASH_FORMAT_V1 0x31524353u
#define SPRAY_FLASH_FORMAT_V2 0x32524353u
#define SPRAY_FLASH_FORMAT 0x33524353u
/* Keep the original 28-byte record stride and CRC coverage: old records and
 * both existing flash banks must remain readable after an OTA upgrade. */
typedef struct {
    uint32_t format, generation, travel, angles, direction, crc, commit;
} spray_record_t;
static inline bool spray_record_decode(const spray_record_t *r,spray_profile_t *p) {
    const uint32_t opened=r->angles&0xffffu,closed=r->angles>>16;
    const uint32_t ratio=r->format==SPRAY_FLASH_FORMAT_V1?100u:(r->direction>>8)&255u;
    const bool v3=r->format==SPRAY_FLASH_FORMAT;
    const bool partial_allowed=v3 || r->format==SPRAY_FLASH_FORMAT_V2;
    const uint16_t release=v3?(uint16_t)(r->direction>>16):0;
    if(r->commit || (!partial_allowed && r->format!=SPRAY_FLASH_FORMAT_V1) ||
       r->travel<16 || r->travel>RC_SPRAY_MAX_POSITION ||
       (opened?(opened<600 || opened>2400):!partial_allowed) ||
       (closed?(closed<600 || closed>2400):!partial_allowed) ||
       (opened && closed && opened==closed) ||
       (r->format==SPRAY_FLASH_FORMAT_V1?r->direction>1u:(r->direction&(v3?0xfeu:~0xff01u))!=0) ||
       release>RC_LIMIT_RELEASE_PULSES || release>r->travel ||
       (ratio!=50 && ratio!=75 && ratio!=100)) return false;
    *p=(spray_profile_t){(int32_t)r->travel,(uint16_t)opened,(uint16_t)closed,
                        (r->direction&1u)!=0,(uint8_t)ratio,release};
    return true;
}
static inline uint32_t spray_record_settings(const spray_profile_t *p) {
    return (p->up_a?1u:0u)|((uint32_t)(p->work_percent?p->work_percent:100u)<<8)|((uint32_t)p->release_pulses<<16);
}
#endif
