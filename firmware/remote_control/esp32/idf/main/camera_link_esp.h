#pragma once
#include "cameras.h"
#ifdef __cplusplus
extern "C" {
#endif
void camera_spi_init(void);
cJSON *camera_spi_status(int id);
void camera_spi_select(bool enabled, unsigned slot, unsigned quality);
bool camera_spi_idle(void);
esp_err_t camera_spi_jpeg(httpd_req_t *req, unsigned slot);
size_t camera_spi_copy(unsigned slot, uint8_t *bytes, size_t capacity, uint32_t *sequence);
size_t camera_spi_copy_with_age(unsigned slot, uint8_t *bytes, size_t capacity, uint32_t *sequence, uint32_t *age_ms);
#ifdef __cplusplus
}
#endif
