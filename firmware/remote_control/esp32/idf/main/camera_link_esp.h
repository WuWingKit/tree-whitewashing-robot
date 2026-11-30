#pragma once
#include "cameras.h"
void camera_spi_init(void);
cJSON *camera_spi_status(int id);
void camera_spi_select(bool enabled, unsigned slot, unsigned quality);
bool camera_spi_idle(void);
esp_err_t camera_spi_jpeg(httpd_req_t *req, unsigned slot);
