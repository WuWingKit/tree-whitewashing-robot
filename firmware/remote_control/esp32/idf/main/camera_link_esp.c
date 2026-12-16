#include <string.h>
#include <stdio.h>
#include "driver/gpio.h"
#include "driver/spi_slave.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "camera_link.h"
#include "camera_link_esp.h"
#ifdef TREE_CAMERA_STM32_HUB
#include "brown_vision.h"
#endif
#include "robot_pinmap.h"

enum { SPI_READY_GPIO = ROBOT_ESP_CAMERA_SPI_READY, SPI_FRESH_MS = 1500, SPI_STOP_MS = 700 };
static DMA_ATTR uint8_t spi_rx[CAMERA_LINK_PACKET], spi_tx[CAMERA_LINK_PACKET];
static SemaphoreHandle_t lock;
static uint8_t *completed, *assembling;
static size_t frame_len, partial;
static uint16_t frame_id, width, height;
static uint32_t interval, frames[2], bad_packets, transfers;
static int64_t frame_ms, link_ms, state_ms, stop_ms;
static camera_usb_state_t usb_state;
static bool enabled, ever_received;
static bool hub_detected;
static uint8_t selected_slot, selected_quality, hub_ports, port_mask, active_port;
static uint16_t command_generation, status_generation;
static bool device_diag;
static uint16_t root_vid,root_pid,child_vid,child_pid;
static uint8_t root_class,child_class,child_phase;

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }
static void spi_ready(spi_slave_transaction_t *t)
{
    (void)t;
    gpio_set_level(SPI_READY_GPIO, 1);
}
static void spi_done(spi_slave_transaction_t *t)
{
    (void)t;
    gpio_set_level(SPI_READY_GPIO, 0);
}
static void consume_frame(const camera_packet_t *p, int64_t now)
{
    if (!enabled || (hub_detected && (status_generation!=command_generation ||
        active_port!=selected_slot+1u || (!!(p->flags&CAMERA_LINK_SECOND_PORT))!=selected_slot))) { partial = 0; return; }
    // A JPEG crossing the stop boundary is not a new stationary observation.
    // The single SPI receiver owns this timestamp until the final packet.
    static int64_t first_packet_ms;
    if (p->offset == 0) { partial = 0; frame_id = p->frame; first_packet_ms = now; }
    if (p->frame != frame_id || p->offset != partial || !p->length ||
        p->length > CAMERA_LINK_MAX_JPEG - partial) {
        ++bad_packets; partial = 0; return;
    }
    memcpy(assembling + partial, p->data, p->length);
    partial += p->length;
    if (p->flags & CAMERA_LINK_LAST) {
        if (camera_is_jpeg(assembling, partial)) {
            uint8_t *old = completed;
            completed = assembling; assembling = old;
            frame_len = partial; frame_ms = first_packet_ms; ++frames[selected_slot];
        } else ++bad_packets;
        partial = 0;
    }
}
static void receiver(void *arg)
{
    (void)arg;
    for (;;) {
        xSemaphoreTake(lock, portMAX_DELAY);
        camera_packet_t command = {.type=CAMERA_LINK_COMMAND,
            .flags=(enabled?1u:0u)|(selected_slot?CAMERA_LINK_SECOND_PORT:0u)|
                   (selected_quality<<CAMERA_QUALITY_SHIFT),.frame=command_generation};
        xSemaphoreGive(lock);
        camera_link_encode(spi_tx, &command);
        spi_slave_transaction_t t = {
            .length = sizeof spi_rx * 8, .rx_buffer = spi_rx, .tx_buffer = spi_tx
        };
        esp_err_t err = spi_slave_transmit(SPI2_HOST, &t, portMAX_DELAY);
        camera_packet_t p;
        int64_t now = now_ms();
        xSemaphoreTake(lock, portMAX_DELAY);
        if (err == ESP_OK) ++transfers;
        if (err != ESP_OK || t.trans_len != t.length || !camera_link_decode(spi_rx, &p)) {
            ++bad_packets; partial = 0;
        } else {
            ever_received = true; link_ms = now;
            if (p.type == CAMERA_LINK_STATUS && (p.length == 8 || p.length == CAMERA_LINK_STATUS_HUB_SIZE ||
                p.length == CAMERA_LINK_STATUS_DIAG_SIZE) && p.flags <= CAMERA_USB_ERROR) {
                usb_state = (camera_usb_state_t)p.flags;
                state_ms = now;
                width = camera_read_u16(p.data);
                height = camera_read_u16(p.data + 2);
                interval = camera_read_u32(p.data + 4);
                device_diag = p.length == CAMERA_LINK_STATUS_DIAG_SIZE;
                hub_detected = p.length == CAMERA_LINK_STATUS_HUB_SIZE || (device_diag && (p.data[11]&1u));
                if(device_diag) {
                    root_vid=camera_read_u16(p.data+12);root_pid=camera_read_u16(p.data+14);root_class=p.data[16];
                    child_vid=camera_read_u16(p.data+18);child_pid=camera_read_u16(p.data+20);
                    child_class=p.data[22];child_phase=p.data[23];
                }
                hub_ports = hub_detected ? p.data[8] : 0;
                port_mask = hub_detected ? (p.data[9]&3u) : 0;
                active_port = hub_detected ? p.data[10] : 1;
                status_generation = p.frame;
                if (usb_state != CAMERA_USB_STREAMING || (hub_detected && active_port!=selected_slot+1u))
                    partial=frame_len=0;
            } else if (p.type == CAMERA_LINK_FRAME) {
                consume_frame(&p, now);
            }
        }
        xSemaphoreGive(lock);
        if (err != ESP_OK) vTaskDelay(pdMS_TO_TICKS(10));
    }
}
void camera_spi_init(void)
{
    lock = xSemaphoreCreateMutex();
    completed = heap_caps_malloc(CAMERA_LINK_MAX_JPEG, MALLOC_CAP_SPIRAM);
    assembling = heap_caps_malloc(CAMERA_LINK_MAX_JPEG, MALLOC_CAP_SPIRAM);
    ESP_ERROR_CHECK(lock && completed && assembling ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(gpio_reset_pin(SPI_READY_GPIO));
    ESP_ERROR_CHECK(gpio_set_level(SPI_READY_GPIO, 0));
    ESP_ERROR_CHECK(gpio_set_direction(SPI_READY_GPIO, GPIO_MODE_OUTPUT));
    spi_bus_config_t bus = {
        .mosi_io_num = ROBOT_ESP_CAMERA_SPI_MOSI, .miso_io_num = ROBOT_ESP_CAMERA_SPI_MISO,
        .sclk_io_num = ROBOT_ESP_CAMERA_SPI_SCK,
        .quadwp_io_num = -1, .quadhd_io_num = -1,
        .max_transfer_sz = CAMERA_LINK_PACKET
    };
    spi_slave_interface_config_t slave = {
        .spics_io_num = ROBOT_ESP_CAMERA_SPI_CS, .queue_size = 1, .mode = 0,
        .post_setup_cb = spi_ready, .post_trans_cb = spi_done
    };
    ESP_ERROR_CHECK(gpio_set_pull_mode(ROBOT_ESP_CAMERA_SPI_CS, GPIO_PULLUP_ONLY));
    ESP_ERROR_CHECK(spi_slave_initialize(SPI2_HOST, &bus, &slave, SPI_DMA_CH_AUTO));
    ESP_ERROR_CHECK(xTaskCreate(receiver, "camera_spi", 4096, NULL, 6, NULL) == pdPASS
                    ? ESP_OK : ESP_ERR_NO_MEM);
}
void camera_spi_select(bool value, unsigned slot, unsigned quality)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    if (enabled != value || (value && (hub_detected || selected_slot!=slot || selected_quality!=quality))) {
        enabled = value;
        selected_slot=(uint8_t)slot;
        selected_quality=value?(uint8_t)quality:CAMERA_QUALITY_LOW;
        ++command_generation;
        partial = frame_len = 0;
        if (!value) stop_ms = now_ms();
    }
    xSemaphoreGive(lock);
}
bool camera_spi_idle(void)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    bool idle = !enabled && (!stop_ms || (state_ms >= stop_ms && usb_state != CAMERA_USB_STREAMING) ||
                 now_ms() - stop_ms >= SPI_STOP_MS);
    xSemaphoreGive(lock);
    return idle;
}
cJSON *camera_spi_status(int id)
{
    static const char *states[] = {"waiting for camera", "enumerating", "ready", "streaming",
                                    "no supported MJPEG mode", "USB transfer failed"};
    /* Only sample primitive fields while holding the SPI receiver mutex.
       Building the cJSON tree allocates dozens of objects per camera. */
    xSemaphoreTake(lock, portMAX_DELAY);
    int64_t now = now_ms();
    bool connected = ever_received && now - link_ms <= SPI_FRESH_MS;
    bool direct_ready=usb_state==CAMERA_USB_READY || usb_state==CAMERA_USB_STREAMING;
#ifdef TREE_CAMERA_STM32_HUB
    unsigned slot=(unsigned)id;
#else
    unsigned slot=0;
#endif
    bool present=connected && (hub_detected?!!(port_mask&(1u<<slot)):(slot==0 && direct_ready));
    bool selected=enabled && selected_slot==slot;
    bool matching=active_port==slot+1u && (!hub_detected || status_generation==command_generation);
    const bool hub=hub_detected, diag=device_diag, have_frame=frame_len!=0;
    const unsigned ports=hub_ports, quality=selected_quality, state=usb_state;
    const unsigned vid=root_vid, pid=root_pid, cls=root_class, child_v=child_vid,
                   child_p=child_pid, child_c=child_class, phase=child_phase;
    const unsigned w=width,h=height,period=interval,received=frames[slot],
                   bad=bad_packets,total=transfers;
    const int64_t age=now-frame_ms;
    xSemaphoreGive(lock);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "id", id);
    cJSON_AddStringToObject(o, "source", "stm32-spi");
    cJSON_AddBoolToObject(o, "spi_online", connected);
    cJSON_AddBoolToObject(o, "present", present);
    cJSON_AddNumberToObject(o, "usb_address", 0);
    cJSON_AddBoolToObject(o, "hub_detected", connected && hub);
    cJSON_AddBoolToObject(o, "device_diagnostics", connected && diag);
    if(connected && diag) {
        cJSON_AddNumberToObject(o,"root_vid",vid);cJSON_AddNumberToObject(o,"root_pid",pid);
        cJSON_AddNumberToObject(o,"root_class",cls);
        cJSON_AddNumberToObject(o,"child_vid",child_v);cJSON_AddNumberToObject(o,"child_pid",child_p);
        cJSON_AddNumberToObject(o,"child_class",child_c);cJSON_AddNumberToObject(o,"child_phase",phase);
    }
    cJSON_AddNumberToObject(o, "hub_ports", connected ? ports : 0);
    cJSON_AddNumberToObject(o, "hub_port", slot+1);
    cJSON_AddBoolToObject(o, "streaming", present && selected && matching && state==CAMERA_USB_STREAMING);
    cJSON_AddNumberToObject(o, "selected", selected ? (int)quality : -1);
    if (matching && w && h) {
        cJSON_AddNumberToObject(o, "width", w);
        cJSON_AddNumberToObject(o, "height", h);
    }
    cJSON_AddStringToObject(o, "error", !connected?"no SPI data from STM32":matching && state<sizeof states/sizeof states[0]?states[state]:present?"port connected":"waiting for camera");
    cJSON_AddBoolToObject(o, "start_failed", selected && matching && (state==CAMERA_USB_UNSUPPORTED || state==CAMERA_USB_ERROR));
    cJSON_AddNumberToObject(o, "frames", received);
    cJSON_AddNumberToObject(o, "bad_frames", bad);
    cJSON_AddNumberToObject(o, "spi_transfers", total);
    if (have_frame && selected) cJSON_AddNumberToObject(o, "frame_age_ms", age);
    else cJSON_AddNullToObject(o, "frame_age_ms");
    cJSON *formats = cJSON_AddArrayToObject(o, "formats");
    if (present && (hub || (w && h))) {
        const char *profiles[] = {"流畅 · 最低分辨率", "均衡 · 优先 320×240", "清晰 · 最高 640×480"};
        const unsigned count = hub ? CAMERA_QUALITY_HIGH + 1u : 1u;
        for (unsigned index = 0; index < count; ++index) {
            cJSON *f = cJSON_CreateObject();
            cJSON_AddItemToArray(formats, f);
            cJSON_AddNumberToObject(f, "index", index);
            cJSON_AddNumberToObject(f, "width", hub ? 0 : w);
            cJSON_AddNumberToObject(f, "height", hub ? 0 : h);
            cJSON_AddStringToObject(f, "encoding", "MJPEG");
            if (hub) cJSON_AddStringToObject(f, "label", profiles[index]);
            cJSON_AddNumberToObject(f, "default_fps", matching && period ? 10000000.0 / period : 0);
        }
    }
    return o;
}
esp_err_t camera_spi_jpeg(httpd_req_t *req, unsigned slot)
{
    uint8_t *copy = heap_caps_malloc(CAMERA_LINK_MAX_JPEG, MALLOC_CAP_SPIRAM);
    if (!copy) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no PSRAM");
    int64_t age=0;size_t len=0;uint32_t seq=0;bool processed=false;
#ifdef TREE_CAMERA_STM32_HUB
    processed=brown_vision_selected(slot);
    if(processed) {uint32_t source_age=0;len=brown_vision_copy_with_age(slot,copy,CAMERA_LINK_MAX_JPEG,&seq,&source_age);age=source_age;}
    else
#endif
    {
        xSemaphoreTake(lock, portMAX_DELAY);
        age=now_ms()-frame_ms;
        len=enabled && selected_slot==slot && age>=0 && age<=SPI_FRESH_MS?frame_len:0;
        seq=frames[slot];if(len)memcpy(copy,completed,len);
        xSemaphoreGive(lock);
    }
    httpd_resp_set_hdr(req,"X-Vision-Processed",processed?"1":"0");
    if (!len) { free(copy); return sensor_busy(req, "waiting for first STM32 JPEG"); }
    char n[32];
    snprintf(n, sizeof n, "%lu", (unsigned long)seq);
    /* The preview already holds this frame. Avoid retransmitting a JPEG
       while the USB camera catches up. The lease was renewed by the caller. */
    char query[64], after[12];
    if (httpd_req_get_url_query_str(req,query,sizeof query)==ESP_OK &&
        httpd_query_key_value(query,"after",after,sizeof after)==ESP_OK && !strcmp(n,after)) {
        free(copy);
        httpd_resp_set_hdr(req,"Cache-Control","no-store");
        httpd_resp_set_status(req,"204 No Content");
        return httpd_resp_send(req,NULL,0);
    }
    httpd_resp_set_hdr(req, "X-Frame-Seq", n);
    char age_text[32];
    snprintf(age_text, sizeof age_text, "%lld", (long long)age);
    httpd_resp_set_hdr(req, "X-Frame-Age-Ms", age_text);
    httpd_resp_set_type(req, "image/jpeg");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t e = httpd_resp_send(req, (const char *)copy, len);
    free(copy);
    return e;
}

size_t camera_spi_copy_with_age(unsigned slot, uint8_t *bytes, size_t capacity, uint32_t *sequence, uint32_t *age_ms)
{
    if (age_ms) *age_ms=UINT32_MAX;
    if (slot>=2 || !bytes || !sequence) return 0;
    xSemaphoreTake(lock, portMAX_DELAY);
    const int64_t age=now_ms()-frame_ms;
    size_t len=enabled && selected_slot==slot && age>=0 && age<=SPI_FRESH_MS && frame_len<=capacity ? frame_len : 0;
    if (len) {
        memcpy(bytes, completed, len);
        *sequence=frames[slot];
        if (age_ms) *age_ms=(uint32_t)age;
    }
    xSemaphoreGive(lock);
    return len;
}
size_t camera_spi_copy(unsigned slot, uint8_t *bytes, size_t capacity, uint32_t *sequence)
{
    return camera_spi_copy_with_age(slot,bytes,capacity,sequence,NULL);
}
