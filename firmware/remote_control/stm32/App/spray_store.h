#ifndef SPRAY_STORE_H
#define SPRAY_STORE_H

#if defined(TREE_STM32_SLOT)
/* STM32F407 sectors 2 and 3 lie outside both OTA slots and boot sector 0. */
#define SPRAY_FLASH_A 0x08008000u
#define SPRAY_FLASH_B 0x0800c000u
#define SPRAY_FLASH_SIZE 0x4000u
#define SPRAY_FLASH_FORMAT 0x31524353u

typedef struct {
    uint32_t format, generation, travel, angles, direction, crc, commit;
} spray_record_t;

static const uint32_t spray_sector_address[]={SPRAY_FLASH_A,SPRAY_FLASH_B};
static const uint32_t spray_sector_id[]={FLASH_SECTOR_2,FLASH_SECTOR_3};

static bool spray_flash_valid(const spray_record_t *record) {
    const uint32_t opened=record->angles&0xffffu,closed=record->angles>>16;
    return record->commit==0u && record->format==SPRAY_FLASH_FORMAT &&
           record->travel>=16 && record->travel<=RC_SPRAY_MAX_POSITION &&
           opened>=600 && opened<=2400 && closed>=600 && closed<=2400 &&
           opened!=closed && record->direction<=1u &&
           record->crc==stm32_ota_crc32((const uint8_t *)record,sizeof(*record)-sizeof(record->crc)-sizeof(record->commit));
}

static const spray_record_t *spray_flash_latest(unsigned *sector) {
    const spray_record_t *latest=NULL;
    for(unsigned bank=0;bank<2;++bank) {
        const spray_record_t *start=(const spray_record_t *)spray_sector_address[bank];
        for(unsigned i=0;i<SPRAY_FLASH_SIZE/sizeof(*start);++i) {
            const spray_record_t *record=&start[i];
            if(spray_flash_valid(record) &&
               (!latest || (int32_t)(record->generation-latest->generation)>0)) {
                latest=record;
                *sector=bank;
            }
        }
    }
    return latest;
}

static void spray_flash_load(spray_profile_t *profile) {
    unsigned sector=0;
    const spray_record_t *record=spray_flash_latest(&sector);
    if(!record) return;
    profile->travel=(int32_t)record->travel;
    profile->opened=(uint16_t)record->angles;
    profile->closed=(uint16_t)(record->angles>>16);
    profile->up_a=record->direction!=0;
}

static uint32_t spray_flash_empty(unsigned bank) {
    const uint32_t start=spray_sector_address[bank];
    for(uint32_t offset=0;offset+sizeof(spray_record_t)<=SPRAY_FLASH_SIZE;offset+=sizeof(spray_record_t)) {
        const uint32_t *words=(const uint32_t *)(start+offset);
        bool free=true;
        for(unsigned n=0;n<sizeof(spray_record_t)/sizeof(*words);++n)
            if(words[n]!=0xffffffffu) {free=false;break;}
        if(free) return start+offset;
    }
    return 0;
}

static bool spray_flash_save(const spray_profile_t *profile) {
    unsigned bank=0;
    const spray_record_t *latest=spray_flash_latest(&bank);
    const uint32_t generation=latest?latest->generation+1u:1u;
    uint32_t address=spray_flash_empty(bank);
    if(HAL_FLASH_Unlock()!=HAL_OK) return false;
    bool ok=true;
    if(!address) {
        /* Erase the other sector. A power cut keeps the previously committed slot. */
        bank^=1u;
        FLASH_EraseInitTypeDef erase={0};
        uint32_t failed;
        erase.TypeErase=FLASH_TYPEERASE_SECTORS;
        erase.Sector=spray_sector_id[bank];
        erase.NbSectors=1;
        erase.VoltageRange=FLASH_VOLTAGE_RANGE_3;
        ok=HAL_FLASHEx_Erase(&erase,&failed)==HAL_OK;
        address=spray_sector_address[bank];
    }
    spray_record_t record={SPRAY_FLASH_FORMAT,generation,(uint32_t)profile->travel,
                           ((uint32_t)profile->closed<<16)|profile->opened,profile->up_a?1u:0u,0,0};
    record.crc=stm32_ota_crc32((const uint8_t *)&record,sizeof(record)-sizeof(record.crc)-sizeof(record.commit));
    const uint32_t words[]={record.format,record.generation,record.travel,record.angles,record.direction,record.crc,record.commit};
    /* Program commit flag last so incomplete writes are ignored on the next boot. */
    for(unsigned n=0;ok && n<sizeof(words)/sizeof(words[0]);++n)
        ok=HAL_FLASH_Program(FLASH_TYPEPROGRAM_WORD,address+4u*n,words[n])==HAL_OK;
    FLASH_FlushCaches();
    HAL_FLASH_Lock();
    return ok && spray_flash_valid((const spray_record_t *)address);
}
#else
static void spray_flash_load(spray_profile_t *profile) {(void)profile;}
static bool spray_flash_save(const spray_profile_t *profile) {(void)profile;return false;}
#endif
#endif
