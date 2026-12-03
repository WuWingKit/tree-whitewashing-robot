#include "camera_f407.h"
#include "camera_link.h"
#include "usbh_core.h"
#include "robot_pinmap.h"
#include <stdio.h>

#define NO_PIPE 0xffu
#define COMMAND_TIMEOUT_MS 500u
enum { VIDEO_CLASS = 14, VIDEO_CONTROL = 1, VIDEO_STREAMING = 2,
       CLASS_IF = 0x24, MJPEG_FORMAT = 6, MJPEG_FRAME = 7,
       UVC_FID = 1, UVC_EOF = 2, UVC_ERR = 0x40 };
enum { SET_PROBE, GET_PROBE, SET_COMMIT, NEGOTIATED };
typedef struct {
    uint8_t interface, format, frame, endpoint, alternate, type, period;
    uint16_t width, height, max_packet;
    uint32_t interval, max_payload;
} video_mode_t;

static USBH_HandleTypeDef host;
static SPI_HandleTypeDef spi;
static camera_usb_state_t state;
static video_mode_t mode;
static uint32_t usb_packet_words[16];
static uint8_t jpeg[CAMERA_LINK_MAX_JPEG];
static uint8_t probe[48], tx[CAMERA_LINK_PACKET], rx[CAMERA_LINK_PACKET];
static uint8_t probe_len, negotiation, pipe = NO_PIPE, frame_fid, payload_flags;
static uint32_t captured, pending, sent, bulk_offset;
static uint32_t last_command, last_spi, last_status, last_isoc_slot, urb_started;
static uint16_t frame_sequence;
static bool enabled, spi_ok, host_ok, active, setting_alt, urb_pending, fid_known, discard, isoc_slot_known;
static uint16_t spi_attempts, spi_acks;
static uint32_t jpeg_ok, jpeg_bad, payload_gaps, jpeg_last_size;
static uint32_t jpeg_head, jpeg_tail;
static bool reprobe;
static uint8_t requested_port;
static uint16_t request_generation;
static uint8_t requested_quality, child_quality;
static uint32_t last_good_frame_at, smaller_than;
static uint16_t previous_width, previous_height;
static uint8_t stream_failure;

enum { HUB_DESC, HUB_POWER, HUB_WAIT_POWER, HUB_SCAN, HUB_DISABLE, HUB_CLEAR_CONNECTION, HUB_RESET, HUB_WAIT_RESET,
       HUB_CLEAR_RESET, HUB_SETTLE };
enum { CHILD_NONE, CHILD_DEV, CHILD_ADDR, CHILD_FULL_DEV, CHILD_CFG_HEAD, CHILD_CFG, CHILD_SET_CFG,
       CHILD_PROBE, CHILD_STREAM, CHILD_FAILED };
enum { HUB_MAX_PORTS=8, HUB_CAMERA_PORTS=2, HUB_PORT_ENABLE=1, HUB_PORT_RESET=4,
       HUB_PORT_POWER=8, HUB_C_PORT_CONNECTION=16, HUB_C_PORT_RESET=20 };
static USBH_HandleTypeDef child;
static uint32_t hub_deadline, hub_poll_at, child_started, child_ready_at;
static uint16_t hub_selection_generation;
static uint8_t hub_phase, hub_ports, hub_connected, hub_port, scan_port, power_port;
static uint8_t child_phase, child_port, active_slot, failed_phase, retries;
static uint8_t slot_ports[HUB_CAMERA_PORTS];
static uint8_t hub_data[8];
static bool hub_active, hub_failed;


static void debug_uart_init(void)
{
    GPIO_InitTypeDef pin = {0};
    __HAL_RCC_USART1_CLK_ENABLE();
    __HAL_RCC_GPIOA_CLK_ENABLE();
    pin.Pin = GPIO_PIN_9;
    pin.Mode = GPIO_MODE_AF_PP;
    pin.Alternate = GPIO_AF7_USART1;
    pin.Speed = GPIO_SPEED_FREQ_HIGH;
    HAL_GPIO_Init(GPIOA, &pin);
    USART1->BRR = (HAL_RCC_GetPCLK2Freq() + 57600u) / 115200u;
    USART1->CR1 = USART_CR1_UE | USART_CR1_TE;
}
/* Record the descriptors reported at the live USB speed, independently of mode selection. */
static void debug_camera_modes(const USBH_HandleTypeDef *h, char *out, size_t capacity)
{
    const uint8_t *cfg=h->device.CfgDesc_Raw;
    const uint16_t total=h->device.CfgDesc.wTotalLength;
    uint16_t offset=0;
    uint8_t format=0;
    bool video_stream=false;
    size_t written=0;
    out[0]='\0';
    while (total <= sizeof h->device.CfgDesc_Raw && offset+2u<=total) {
        const uint8_t *d=cfg+offset;
        const uint8_t len=d[0];
        if (len<2 || len>total-offset) break;
        if (d[1]==4 && len>=9) {
            video_stream=d[5]==VIDEO_CLASS && d[6]==VIDEO_STREAMING && d[3]==0;
            format=0;
        } else if (video_stream && d[1]==CLASS_IF && len>=4) {
            if (d[2]==MJPEG_FORMAT || d[2]==4 || d[2]==0x10) format=d[2];
            else if (format && len>=9 && (d[2]==MJPEG_FRAME || d[2]==5 || d[2]==0x11)) {
                int n=snprintf(out+written,capacity-written,"%s%u:%ux%u",written?",":"",
                               format,camera_read_u16(d+5),camera_read_u16(d+7));
                if (n<0 || (size_t)n>=capacity-written) break;
                written+=(size_t)n;
            }
        }
        offset+=len;
    }
}
extern bool upper_servo_uart_busy(void);

static void debug_poll(uint32_t now)
{
    if (upper_servo_uart_busy()) return;
    static uint32_t last_ms;
    static char line[760];
    static unsigned pos, length;
    if (pos == length && now - last_ms >= 1000u) {
        uint32_t regs[11];
        char modes[160];
        debug_camera_modes(hub_active ? &child : &host,modes,sizeof modes);
        camera_usb_debug(regs);
        last_ms = now;
        int written = snprintf(line, sizeof line,
            "USB2 state=%u host=%u enum=%u req=%u ctl=%u tick=%lu port=%08lX int=%08lX ch0=%08lX char=%08lX size=%08lX urb=%02lX hc=%02lX vid=%04X pid=%04X cfg=%u mps=%u iso=%lu/%lu/%lu bytes=%lu gaps=%lu jpeg=%lu/%lu short=%lu:%04lX:%04lX hub=%u/%u mask=%02X slots=%u/%u active=%u phase=%u child=%04X:%04X cphase=%u failed=%u tries=%u mode=%ux%u quality=%u ask=%u prev=%ux%u fail_stream=%u child_cfg=%u advertised=%s\r\n",
            state, host.gState, host.EnumState, host.RequestState, host.Control.state,
            (unsigned long)host.Timer, (unsigned long)regs[0], (unsigned long)regs[1],
            (unsigned long)regs[2], (unsigned long)regs[3], (unsigned long)regs[4],
            (unsigned long)regs[5], (unsigned long)regs[6], host.device.DevDesc.idVendor,
            host.device.DevDesc.idProduct, host.device.CfgDesc.wTotalLength, mode.max_packet,
            (unsigned long)regs[7], (unsigned long)regs[8], (unsigned long)regs[9], (unsigned long)regs[10],
            (unsigned long)payload_gaps, (unsigned long)jpeg_ok, (unsigned long)jpeg_bad,
            (unsigned long)jpeg_last_size, (unsigned long)jpeg_head, (unsigned long)jpeg_tail,
            hub_active, hub_ports, hub_connected, slot_ports[0], slot_ports[1], child_port,
            hub_phase, child.device.DevDesc.idVendor, child.device.DevDesc.idProduct, child_phase,
            failed_phase, retries, mode.width, mode.height, child_quality, requested_quality,
            previous_width, previous_height, stream_failure, child.device.CfgDesc.wTotalLength,modes);
        pos = 0;
        length = written > 0 && written < sizeof line ? (unsigned)written : 0;
    }
    if (pos < length && (USART1->SR & USART_SR_TXE))
        USART1->DR = (uint8_t)line[pos++];
}

static bool find_mjpeg(const uint8_t *cfg, uint16_t length, video_mode_t *best)
{
    uint8_t interface = 0xffu, format = 0;
    uint32_t best_rank = UINT32_MAX;
    /* The directly attached camera keeps the original low-bandwidth profile. */
    const uint8_t quality = hub_active ? child_quality : CAMERA_QUALITY_LOW;
    const uint16_t max_width = quality == CAMERA_QUALITY_HIGH ? 640u : 320u;
    const uint16_t max_height = quality == CAMERA_QUALITY_HIGH ? 480u : 240u;
    uint16_t pos = 0;
    while (pos + 2u <= length) {
        const uint8_t *d = cfg + pos;
        uint8_t n = d[0];
        if (n < 2 || n > length - pos) return false;
        if (d[1] == 4 && n >= 9) {
            interface = d[5] == VIDEO_CLASS && d[6] == VIDEO_STREAMING && d[3] == 0 ? d[2] : 0xffu;
            format = 0;
            if (d[5] == VIDEO_CLASS && d[6] == VIDEO_CONTROL && d[3] == 0 && pos + n + 5u <= length) {
                const uint8_t *vc = d + n;
                if (vc[0] >= 5 && vc[1] == CLASS_IF && vc[2] == 1) {
                    uint16_t version = camera_read_u16(vc + 3);
                    probe_len = version >= 0x0150 ? 48 : (version >= 0x0110 ? 34 : 26);
                }
            }
        } else if (interface != 0xffu && d[1] == CLASS_IF && n >= 4) {
            if (d[2] == MJPEG_FORMAT) format = d[3];
            else if (d[2] == MJPEG_FRAME && format && n >= 26) {
                uint16_t w = camera_read_u16(d + 5), h = camera_read_u16(d + 7);
                uint32_t area = (uint32_t)w * h;
                uint32_t interval = camera_read_u32(d + 21);
                unsigned i;
                /* Prefer the slowest advertised interval at each resolution. */
                if (d[25] == 0 && n >= 38) interval = camera_read_u32(d + 30);
                else for (i = 0; i < d[25] && 30u + 4u * i <= n; ++i) {
                    uint32_t candidate = camera_read_u32(d + 26 + i * 4u);
                    if (candidate > interval) interval = candidate;
                }
                const uint32_t ceiling = 640u * 480u;
                const bool fits = w <= max_width && h <= max_height;
                const bool balanced_alternative = quality == CAMERA_QUALITY_STANDARD &&
                    w <= 352u && h <= 288u;
                /* Prefer the advertised 320x240 band, then 352x288 only if the
                   best smaller mode is 160x120 or less. Retain a last-resort mode. */
                uint32_t rank = area;
                if (quality != CAMERA_QUALITY_LOW) {
                    if (fits && area > 160u * 120u) rank = ceiling - area;
                    else if (balanced_alternative && !fits) rank = ceiling + area;
                    else rank = 2u * ceiling + area;
                }
                if (area && w <= 640 && h <= 480 && interval && d[3] &&
                    (!hub_active || !smaller_than || area < smaller_than) &&
                    (rank < best_rank || (rank == best_rank && interval > best->interval))) {
                    best_rank = rank;
                    best->interface = interface;
                    best->format = format; best->frame = d[3];
                    best->width = w; best->height = h; best->interval = interval;
                }
            } else if (d[2] == 4 || d[2] == 0x0a || d[2] == 0x10 || d[2] == 0x12) format = 0;
        }
        pos += n;
    }
    return best_rank != UINT32_MAX;
}
static bool find_endpoint(const uint8_t *cfg, uint16_t length, video_mode_t *m)
{
    bool matching = false;
    uint8_t alternate = 0;
    uint16_t pos = 0;
    while (pos + 2u <= length) {
        const uint8_t *d = cfg + pos;
        uint8_t n = d[0];
        if (n < 2 || n > length - pos) return false;
        if (d[1] == 4 && n >= 9) {
            matching = d[2] == m->interface && d[5] == VIDEO_CLASS && d[6] == VIDEO_STREAMING;
            alternate = d[3];
        } else if (matching && d[1] == 5 && n >= 7 && (d[2] & 0x80u)) {
            uint8_t type = d[3] & 3u;
            uint16_t bytes = camera_read_u16(d + 4);
            bool isoc = type == USBH_EP_ISO && alternate && d[6] >= 1 && d[6] <= 8 &&
                        bytes <= 1023u && bytes >= m->max_payload;
            bool bulk = type == USBH_EP_BULK && alternate == 0 && bytes <= 64;
            if (bytes && (isoc || bulk) && (!m->max_packet || bytes < m->max_packet)) {
                m->max_packet = bytes; m->type = type; m->endpoint = d[2];
                m->alternate = alternate; m->period = isoc ? (uint8_t)(1u << (d[6] - 1u)) : 0;
            }
        }
        pos += n;
    }
    return m->max_packet != 0;
}

static void reset_capture(void)
{
    captured = pending = sent = bulk_offset = 0;
    fid_known = urb_pending = isoc_slot_known = false;
    discard = true;
}
static void close_pipe(USBH_HandleTypeDef *h)
{
    if (pipe == NO_PIPE) return;
    USBH_ClosePipe(h, pipe);
    USBH_FreePipe(h, pipe);
    pipe = NO_PIPE;
}
static void prepare_probe(void)
{
    memset(probe, 0, sizeof probe);
    camera_write_u16(probe, 1); /* Request the advertised interval. */
    probe[2] = mode.format;
    probe[3] = mode.frame;
    camera_write_u32(probe + 4, mode.interval);
    negotiation = SET_PROBE;
}
static USBH_StatusTypeDef video_init(USBH_HandleTypeDef *h)
{
    memset(&mode, 0, sizeof mode);
    probe_len = 26;
    if (h->device.speed != USBH_SPEED_FULL ||
        h->device.CfgDesc.wTotalLength > sizeof h->device.CfgDesc_Raw ||
        !find_mjpeg(h->device.CfgDesc_Raw, h->device.CfgDesc.wTotalLength, &mode)) {
        state = CAMERA_USB_UNSUPPORTED;
        return USBH_FAIL;
    }
    reprobe = false;
    prepare_probe();
    return USBH_OK;
}
static USBH_StatusTypeDef video_deinit(USBH_HandleTypeDef *h)
{
    close_pipe(h);
    reset_capture();
    active = setting_alt = false;
    state = CAMERA_USB_WAITING;
    memset(&mode, 0, sizeof mode);
    return USBH_OK;
}
static USBH_StatusTypeDef probe_request(USBH_HandleTypeDef *h)
{
    if (h->RequestState == CMD_SEND) {
        h->Control.setup.b.bmRequestType = negotiation == GET_PROBE ? 0xa1 : 0x21;
        h->Control.setup.b.bRequest = negotiation == GET_PROBE ? 0x81 : 1;
        h->Control.setup.b.wValue.w = negotiation == SET_COMMIT ? 0x0200 : 0x0100;
        h->Control.setup.b.wIndex.w = mode.interface;
        h->Control.setup.b.wLength.w = probe_len;
    }
    return USBH_CtlReq(h, probe, probe_len);
}
static USBH_StatusTypeDef video_requests(USBH_HandleTypeDef *h)
{
    if (negotiation == NEGOTIATED) return USBH_OK;
    USBH_StatusTypeDef result = probe_request(h);
    if (result == USBH_BUSY) return result;
    if (result != USBH_OK) { state = CAMERA_USB_ERROR; return USBH_FAIL; }
    if (negotiation == GET_PROBE) {
        mode.max_payload = camera_read_u32(probe + 22);
        mode.max_packet = 0;
        if (camera_read_u32(probe + 4)) mode.interval = camera_read_u32(probe + 4);
        if (probe[2] != mode.format || probe[3] != mode.frame || mode.max_payload < 2u ||
            !find_endpoint(h->device.CfgDesc_Raw, h->device.CfgDesc.wTotalLength, &mode)) {
            state = CAMERA_USB_UNSUPPORTED;
            return USBH_FAIL;
        }
    }
    if (++negotiation != NEGOTIATED) return USBH_BUSY;
    state = CAMERA_USB_READY;
    return USBH_OK;
}

static void finish_frame(void)
{
    uint32_t image_size = captured;
    /* Some UVC cameras pad MJPEG payloads with zeros after the EOI marker. */
    while (image_size > 4 && jpeg[image_size - 1] == 0) --image_size;
    if (!discard && !pending && camera_is_jpeg(jpeg, image_size)) {
        pending = image_size;
        sent = 0;
        ++frame_sequence;
        ++jpeg_ok;
        last_good_frame_at = HAL_GetTick();
    } else if (captured >= 2) {
        ++jpeg_bad;
        jpeg_last_size = captured;
        jpeg_head = ((uint32_t)jpeg[0]<<8) | jpeg[1];
        jpeg_tail = ((uint32_t)jpeg[captured-2]<<8) | jpeg[captured-1];
    }
    captured = 0;
    discard = true;
}
static void append_payload(const uint8_t *data, uint32_t length)
{
    if (discard) return;
    if (length > CAMERA_LINK_MAX_JPEG - captured) { discard = true; return; }
    memcpy(jpeg + captured, data, length);
    captured += length;
}
static void receive_packet(const uint8_t *data, uint32_t length)
{
    uint32_t original = length;
    if (!bulk_offset) {
        if (length < 2 || data[0] < 2 || data[0] > length) {
            if (length) discard = true;
            return;
        }
        payload_flags = data[1];
        if (!fid_known || frame_fid != (payload_flags & UVC_FID)) {
            if (fid_known) finish_frame();
            frame_fid = payload_flags & UVC_FID;
            fid_known = true;
            discard = pending != 0;
        }
        if (payload_flags & UVC_ERR) discard = true;
        length -= data[0]; data += data[0];
    }
    append_payload(data, length);
    if (mode.type == USBH_EP_BULK && original == mode.max_packet &&
        bulk_offset + original < mode.max_payload) {
        bulk_offset += original;
        return;
    }
    bulk_offset = 0;
    if (payload_flags & UVC_EOF) finish_frame();
}
static void poll_endpoint(USBH_HandleTypeDef *h, uint32_t now)
{
    if (mode.type == USBH_EP_ISO) {
        const uint8_t *bytes;
        uint16_t length;
        uint32_t slot;
        unsigned budget = 3;
        if (camera_iso_faulted()) {
            close_pipe(h);
            reset_capture();
            state = CAMERA_USB_ERROR;
            return;
        }
        while (budget-- && camera_iso_peek(&bytes, &length, &slot)) {
            if (isoc_slot_known && slot - last_isoc_slot != mode.period) {
                /* If a packet was lost at a frame boundary, require a fresh SOI. */
                captured = 0;
                discard = true;
                ++payload_gaps;
            }
            isoc_slot_known = true;
            last_isoc_slot = slot;
            receive_packet(bytes, length);
            camera_iso_release();
        }
        return;
    }
    if (urb_pending) {
        USBH_URBStateTypeDef result = USBH_LL_GetURBState(h, pipe);
        if (result == USBH_URB_IDLE) {
            if (now - urb_started < 100u) return;
            /* Stop polling a wedged pipe; changing alternate setting can reopen it. */
            close_pipe(h);
            reset_capture();
            state = CAMERA_USB_ERROR;
            return;
        }
        urb_pending = false;
        if (result == USBH_URB_DONE) {
            uint32_t bytes = USBH_LL_GetLastXferSize(h, pipe);
            if (bytes <= mode.max_packet) receive_packet((const uint8_t *)usb_packet_words, bytes);
            else discard = true;
        } else if (result != USBH_URB_NOTREADY && result != USBH_URB_NYET) {
            discard = true;
            bulk_offset = 0;
        }
    }
    USBH_BulkReceiveData(h, (uint8_t *)usb_packet_words, mode.max_packet, pipe);
    urb_started = now;
    urb_pending = true;
}
static USBH_StatusTypeDef video_poll(USBH_HandleTypeDef *h)
{
    uint32_t now = HAL_GetTick();
    bool requested = enabled && now - last_command <= COMMAND_TIMEOUT_MS;
    if (state == CAMERA_USB_ERROR && pipe == NO_PIPE && requested && !setting_alt) return USBH_OK;
    /* After alt 0, negotiate a fresh probe/commit before opening the stream again.
       Finish any in-flight control transfer even if the request arrives or goes away. */
    if (reprobe && !active && !setting_alt && (requested || negotiation != NEGOTIATED)) {
        if (negotiation == NEGOTIATED) prepare_probe();
        USBH_StatusTypeDef result = video_requests(h);
        if (result == USBH_BUSY) return USBH_BUSY;
        reprobe = false;
        if (result != USBH_OK) return USBH_OK;
    }
    if (requested != active || setting_alt) {
        static bool next_active;
        if (!setting_alt) {
            next_active = requested;
            reset_capture();
            if (!next_active) close_pipe(h);
        }
        if (mode.alternate) {
            USBH_StatusTypeDef result = USBH_SetInterface(h, mode.interface, next_active ? mode.alternate : 0);
            setting_alt = result == USBH_BUSY;
            if (setting_alt) return USBH_BUSY;
            if (result != USBH_OK) {
                active = false; state = CAMERA_USB_ERROR; return USBH_OK;
            }
        }
        active = next_active;
        if (!active) reprobe = true;
        if (active) {
            pipe = USBH_AllocPipe(h, mode.endpoint);
            if (pipe == NO_PIPE || USBH_OpenPipe(h, pipe, mode.endpoint, h->device.address,
                                                h->device.speed, mode.type, mode.max_packet) != USBH_OK) {
                close_pipe(h); state = CAMERA_USB_ERROR; return USBH_OK;
            }
            USBH_LL_SetToggle(h, pipe, 0);
            if (mode.type == USBH_EP_ISO) camera_iso_start(mode.max_packet, mode.period);
        }
        state = active ? CAMERA_USB_STREAMING : CAMERA_USB_READY;
    }
    if (active && pipe != NO_PIPE) poll_endpoint(h, now);
    return USBH_OK;
}
static USBH_StatusTypeDef video_sof(USBH_HandleTypeDef *h) { (void)h; return USBH_OK; }
static USBH_ClassTypeDef video = { "UVC", VIDEO_CLASS, video_init, video_deinit,
                                   video_requests, video_poll, video_sof, NULL };

/* The Cube host enumerates the root device. A hub controller here powers and
 * monitors its ports, then enumerates one selected FS camera using its own EP0.
 * Root EP0 uses channels 0/1; child EP0 uses 2/3 and UVC may allocate 4. */
/* Poll every downstream port. Keep the assignment while a camera stays plugged in. */
static void hub_set_port_present(uint8_t port, bool attached)
{
    uint8_t bit = (uint8_t)(1u << (port - 1u));
    if (attached) hub_connected |= bit;
    else hub_connected &= (uint8_t)~bit;
    for (unsigned slot = 0; slot < HUB_CAMERA_PORTS; ++slot)
        if (slot_ports[slot] == port) {
            if (!attached) slot_ports[slot] = 0;
            break;
        }
    for (unsigned slot = 0; slot < HUB_CAMERA_PORTS; ++slot) {
        if (slot_ports[slot]) continue;
        for (uint8_t candidate = 1; candidate <= hub_ports; ++candidate) {
            if ((hub_connected & (1u << (candidate - 1u))) &&
                candidate != slot_ports[0] && candidate != slot_ports[1]) {
                slot_ports[slot] = candidate;
                break;
            }
        }
    }
}

static USBH_StatusTypeDef hub_request(USBH_HandleTypeDef *h, uint8_t type, uint8_t request,
                                    uint16_t value, uint16_t index, uint16_t length)
{
    if (h->RequestState==CMD_SEND) {
        memset(hub_data,0,sizeof hub_data);
        h->Control.setup.b.bmRequestType=type; h->Control.setup.b.bRequest=request;
        h->Control.setup.b.wValue.w=value; h->Control.setup.b.wIndex.w=index;
        h->Control.setup.b.wLength.w=length;
    }
    return USBH_CtlReq(h,hub_data,length);
}

static void hub_close_child(void)
{
    if (child_phase==CHILD_NONE) return;
    video_deinit(&child);
    if (child.device.is_connected) {
        USBH_ClosePipe(&child,child.Control.pipe_in);
        USBH_ClosePipe(&child,child.Control.pipe_out);
        child.device.is_connected=0;
    }
    child_phase=CHILD_NONE;
}

static bool hub_child_ep0(uint8_t size)
{
    return USBH_OpenPipe(&child,child.Control.pipe_in,0x80,child.device.address,USBH_SPEED_FULL,USBH_EP_CONTROL,size)==USBH_OK &&
           USBH_OpenPipe(&child,child.Control.pipe_out,0,child.device.address,USBH_SPEED_FULL,USBH_EP_CONTROL,size)==USBH_OK;
}

static void hub_start_child(USBH_HandleTypeDef *h, uint32_t now)
{
    memset(&child,0,sizeof child);
    child.pData=h->pData;
    child.device.speed=USBH_SPEED_FULL;
    child.device.is_connected=1;
    child.Control.pipe_in=2; child.Control.pipe_out=3;
    child.RequestState=CMD_SEND; child.Timer=h->Timer;
    for (unsigned i=0;i<4;i++) child.Pipes[i]=0x8000u;
    child_phase=CHILD_DEV; child_started=child_ready_at=now;
    if (!hub_child_ep0(64)) {hub_close_child();child_phase=CHILD_FAILED;state=CAMERA_USB_ERROR;}
}

static void hub_poll_child(USBH_HandleTypeDef *h, uint32_t now)
{
    USBH_StatusTypeDef status=USBH_OK;
    if ((int32_t)(now-child_ready_at)<0) return;
    child.Timer=h->Timer;
    switch (child_phase) {
    case CHILD_DEV: status=USBH_Get_DevDesc(&child,8);break;
    case CHILD_ADDR: status=USBH_SetAddress(&child,(uint8_t)(child_port+1));break;
    case CHILD_FULL_DEV: status=USBH_Get_DevDesc(&child,USB_DEVICE_DESC_SIZE);break;
    case CHILD_CFG_HEAD: status=USBH_Get_CfgDesc(&child,9);break;
    case CHILD_CFG: status=USBH_Get_CfgDesc(&child,child.device.CfgDesc.wTotalLength);break;
    case CHILD_SET_CFG: status=USBH_SetCfg(&child,child.device.CfgDesc.bConfigurationValue);break;
    case CHILD_PROBE: status=video_requests(&child);break;
    case CHILD_STREAM:
        (void)video_poll(&child);
        /* The packet just processed can complete a JPEG in the next tick. */
        if (state == CAMERA_USB_ERROR ||
            (child_quality != CAMERA_QUALITY_LOW && HAL_GetTick() - last_good_frame_at >= 3200u)) {
            stream_failure=state==CAMERA_USB_ERROR ? 1u : 2u;
            failed_phase=child_phase;
            previous_width=mode.width;previous_height=mode.height;
            hub_close_child();child_phase=CHILD_FAILED;state=CAMERA_USB_ERROR;
        }
        return;
    default: return;
    }
    if (now-child_started>=5000u || (status!=USBH_OK && status!=USBH_BUSY)) {
        camera_usb_state_t error=state==CAMERA_USB_UNSUPPORTED?state:CAMERA_USB_ERROR;
        failed_phase=child_phase;
        if (child_phase==CHILD_PROBE) {
            previous_width=mode.width;previous_height=mode.height;
            stream_failure=3u;
        }
        hub_close_child();child_phase=CHILD_FAILED;state=error;return;
    }
    if (status==USBH_BUSY) return;
    if (child_phase==CHILD_DEV) {
        uint8_t size=child.device.DevDesc.bMaxPacketSize;
        if ((size!=8 && size!=16 && size!=32 && size!=64) || !hub_child_ep0(size)) status=USBH_FAIL;
    } else if (child_phase==CHILD_ADDR) {
        child.device.address=(uint8_t)(child_port+1);
        status=hub_child_ep0(child.device.DevDesc.bMaxPacketSize)?USBH_OK:USBH_FAIL;
        child_ready_at=now+3u; /* USB address recovery before the next setup packet. */
    } else if (child_phase==CHILD_CFG_HEAD) {
        if (child.device.CfgDesc.wTotalLength<9 || child.device.CfgDesc.wTotalLength>sizeof child.device.CfgDesc_Raw)
            status=USBH_FAIL;
    } else if (child_phase==CHILD_SET_CFG) status=video_init(&child);
    if (status!=USBH_OK) {
        failed_phase=child_phase;
        hub_close_child();child_phase=CHILD_FAILED;state=CAMERA_USB_UNSUPPORTED;return;
    }
    ++child_phase;
    if (child_phase==CHILD_STREAM) last_good_frame_at=now;
}

static USBH_StatusTypeDef hub_init(USBH_HandleTypeDef *h)
{
    (void)h;
    hub_active=true;hub_failed=false;hub_phase=HUB_DESC;hub_connected=hub_ports=child_port=0;
    memset(slot_ports,0,sizeof slot_ports);
    active_slot=failed_phase=retries=0;
    child_phase=CHILD_NONE;state=CAMERA_USB_ENUMERATING;
    return USBH_OK;
}

static USBH_StatusTypeDef hub_deinit(USBH_HandleTypeDef *h)
{
    (void)h;
    hub_close_child();hub_active=false;hub_connected=hub_ports=child_port=active_slot=0;
    memset(slot_ports,0,sizeof slot_ports);
    state=CAMERA_USB_WAITING;
    return USBH_OK;
}

static USBH_StatusTypeDef hub_poll(USBH_HandleTypeDef *h)
{
    USBH_StatusTypeDef result;
    uint32_t now=HAL_GetTick();
    uint8_t slot=enabled && now-last_command<COMMAND_TIMEOUT_MS ? requested_port : 0;
    uint8_t desired=slot ? slot_ports[slot-1u] : 0;
    if (hub_failed) return USBH_OK;
    switch (hub_phase) {
    case HUB_DESC:
        result=hub_request(h,0xa0,6,0x2900,0,7);
        if (result==USBH_OK && hub_data[1]==0x29 && hub_data[2] && hub_data[2]<=HUB_MAX_PORTS) {
            hub_ports=hub_data[2];power_port=1;hub_phase=HUB_POWER;
            hub_deadline=(uint32_t)hub_data[5]*2u+100u;
            if (hub_data[3]&2u) {hub_deadline+=now;hub_phase=HUB_WAIT_POWER;} /* no power switching */
        } else if (result!=USBH_BUSY) {hub_failed=true;state=CAMERA_USB_UNSUPPORTED;}
        break;
    case HUB_POWER:
        result=hub_request(h,0x23,3,HUB_PORT_POWER,power_port,0);
        if (result==USBH_OK && ++power_port>hub_ports) {hub_deadline+=now;hub_phase=HUB_WAIT_POWER;}
        else if (result!=USBH_OK && result!=USBH_BUSY) {hub_failed=true;state=CAMERA_USB_ERROR;}
        break;
    case HUB_WAIT_POWER:
        if ((int32_t)(now-hub_deadline)>=0) {hub_phase=HUB_SCAN;scan_port=1;hub_poll_at=now;state=CAMERA_USB_WAITING;}
        break;
    case HUB_SCAN:
        if (h->RequestState==CMD_SEND) {
            if (child_port && (desired!=child_port || slot!=active_slot ||
                               request_generation!=hub_selection_generation)) {
                hub_port=child_port;hub_close_child();child_port=active_slot=0;
                hub_phase=HUB_DISABLE;break;
            }
            if (child_port && child_phase==CHILD_FAILED &&
                (child_quality!=CAMERA_QUALITY_LOW || (state==CAMERA_USB_ERROR && retries<2))) {
                if (child_quality!=CAMERA_QUALITY_LOW) {
                    const uint32_t previous_area=(uint32_t)previous_width*previous_height;
                    if (previous_area>160u*120u && (!smaller_than || previous_area<smaller_than))
                        smaller_than=previous_area;
                    else {
                        child_quality=CAMERA_QUALITY_LOW;
                        smaller_than=0;
                    }
                } else ++retries;
                hub_close_child();
                hub_phase=HUB_CLEAR_CONNECTION;
                state=CAMERA_USB_ENUMERATING;
                break;
            }
            if (desired && !child_port && (hub_connected&(1u<<(desired-1u)))) {
                hub_port=child_port=desired;active_slot=slot;
                hub_selection_generation=request_generation;
                child_quality=requested_quality;
                smaller_than=0;
                previous_width=previous_height=0;
                stream_failure=failed_phase=retries=0;
                hub_phase=HUB_CLEAR_CONNECTION;state=CAMERA_USB_ENUMERATING;break;
            }
            if ((int32_t)(now-hub_poll_at)<0) {hub_poll_child(h,now);break;}
        }
        result=hub_request(h,0xa3,0,0,scan_port,4);
        if (result!=USBH_BUSY) {
            if (result==USBH_OK) {
                bool attached=(hub_data[0]&1u)!=0;
                hub_set_port_present(scan_port,attached);
                if (child_port==scan_port && (!attached || (hub_data[2]&1u))) {
                    hub_close_child();child_port=active_slot=0;state=CAMERA_USB_WAITING;
                }
            }
            if (++scan_port>hub_ports) scan_port=1;
            hub_poll_at=now+65u;
            hub_poll_child(h,now);
        }
        break;
    case HUB_DISABLE:
        result=hub_request(h,0x23,1,HUB_PORT_ENABLE,hub_port,0);
        if (result==USBH_OK) {hub_phase=HUB_SCAN;state=CAMERA_USB_WAITING;}
        else if (result!=USBH_BUSY) {hub_failed=true;state=CAMERA_USB_ERROR;}
        break;
    case HUB_CLEAR_CONNECTION:
        result=hub_request(h,0x23,1,HUB_C_PORT_CONNECTION,hub_port,0);
        if (result==USBH_OK) hub_phase=HUB_RESET;
        else if (result!=USBH_BUSY) {failed_phase=hub_phase;child_phase=CHILD_FAILED;hub_phase=HUB_SCAN;state=CAMERA_USB_ERROR;}
        break;
    case HUB_RESET:
        result=hub_request(h,0x23,3,HUB_PORT_RESET,hub_port,0);
        if (result==USBH_OK) {hub_deadline=now+600u;hub_poll_at=now+55u;hub_phase=HUB_WAIT_RESET;}
        else if (result!=USBH_BUSY) {failed_phase=hub_phase;child_phase=CHILD_FAILED;hub_phase=HUB_SCAN;state=CAMERA_USB_ERROR;}
        break;
    case HUB_WAIT_RESET:
        if ((int32_t)(now-hub_poll_at)<0) break;
        result=hub_request(h,0xa3,0,0,hub_port,4);
        if (result==USBH_BUSY) break;
        if (result==USBH_OK && (hub_data[0]&0x13u)==3u) {
            if (hub_data[1]&6u) {failed_phase=hub_phase;child_phase=CHILD_FAILED;hub_phase=HUB_SCAN;state=CAMERA_USB_UNSUPPORTED;}
            else hub_phase=HUB_CLEAR_RESET;
        } else if ((int32_t)(now-hub_deadline)>=0) {failed_phase=hub_phase;child_phase=CHILD_FAILED;hub_phase=HUB_SCAN;state=CAMERA_USB_ERROR;}
        else hub_poll_at=now+15u;
        break;
    case HUB_CLEAR_RESET:
        result=hub_request(h,0x23,1,HUB_C_PORT_RESET,hub_port,0);
        if (result==USBH_OK) {hub_poll_at=now+20u;hub_phase=HUB_SETTLE;}
        else if (result!=USBH_BUSY) {failed_phase=hub_phase;child_phase=CHILD_FAILED;hub_phase=HUB_SCAN;state=CAMERA_USB_ERROR;}
        break;
    case HUB_SETTLE:
        if ((int32_t)(now-hub_poll_at)>=0) {
            if (desired==child_port && slot==active_slot && request_generation==hub_selection_generation) hub_start_child(h,now);
            hub_phase=HUB_SCAN;
        }
        break;
    }
    return USBH_OK;
}

static USBH_StatusTypeDef hub_requests(USBH_HandleTypeDef *h) {(void)h;return USBH_OK;}
static USBH_ClassTypeDef hub = {"Hub",9,hub_init,hub_deinit,hub_requests,hub_poll,video_sof,NULL};
static void host_event(USBH_HandleTypeDef *h, uint8_t event)
{
    (void)h;
    if (event == HOST_USER_CONNECTION) state = CAMERA_USB_ENUMERATING;
    else if (event == HOST_USER_DISCONNECTION) state = CAMERA_USB_WAITING;
}

static bool spi_init(void)
{
    GPIO_InitTypeDef pins = {0};
    __HAL_RCC_SPI2_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_GPIOF_CLK_ENABLE();
    HAL_GPIO_WritePin(ROBOT_STM_CAMERA_SPI_CS_PORT, ROBOT_STM_CAMERA_SPI_CS_PIN, GPIO_PIN_SET);
    pins.Pin = ROBOT_STM_CAMERA_SPI_CS_PIN; pins.Mode = GPIO_MODE_OUTPUT_PP;
    pins.Speed = GPIO_SPEED_FREQ_HIGH;
    HAL_GPIO_Init(ROBOT_STM_CAMERA_SPI_CS_PORT, &pins);
    pins.Mode = GPIO_MODE_AF_PP; pins.Alternate = GPIO_AF5_SPI2;
    pins.Pin = ROBOT_STM_CAMERA_SPI_SCK_PIN; HAL_GPIO_Init(ROBOT_STM_CAMERA_SPI_SCK_PORT, &pins);
    pins.Pin = ROBOT_STM_CAMERA_SPI_MISO_PIN; HAL_GPIO_Init(ROBOT_STM_CAMERA_SPI_MISO_PORT, &pins);
    pins.Pin = ROBOT_STM_CAMERA_SPI_MOSI_PIN; HAL_GPIO_Init(ROBOT_STM_CAMERA_SPI_MOSI_PORT, &pins);
    pins.Mode = GPIO_MODE_INPUT; pins.Pin = ROBOT_STM_CAMERA_SPI_READY_PIN; pins.Pull = GPIO_PULLDOWN;
    HAL_GPIO_Init(ROBOT_STM_CAMERA_SPI_READY_PORT, &pins);
    spi.Instance = SPI2;
    spi.Init.Mode = SPI_MODE_MASTER;
    spi.Init.Direction = SPI_DIRECTION_2LINES;
    spi.Init.DataSize = SPI_DATASIZE_8BIT;
    spi.Init.CLKPolarity = SPI_POLARITY_LOW;
    spi.Init.CLKPhase = SPI_PHASE_1EDGE;
    spi.Init.NSS = SPI_NSS_SOFT;
    spi.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_16; /* 42 MHz / 16 = 2.625 MHz. */
    spi.Init.FirstBit = SPI_FIRSTBIT_MSB;
    spi.Init.TIMode = SPI_TIMODE_DISABLE;
    spi.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;
    spi.Init.CRCPolynomial = 7;
    return HAL_SPI_Init(&spi) == HAL_OK;
}
static void spi_poll(uint32_t now)
{
    camera_packet_t packet = {0}, response;
    uint8_t data[CAMERA_LINK_STATUS_DIAG_SIZE]={0};
    /* Each exchange <1 ms normally. Reserve SPI for control/status even with no camera. */
    if (!spi_ok || HAL_GPIO_ReadPin(ROBOT_STM_CAMERA_SPI_READY_PORT, ROBOT_STM_CAMERA_SPI_READY_PIN) != GPIO_PIN_SET ||
        now - last_spi < (pending ? 1u : 20u)) return;
    last_spi = now;
    if (pending && now - last_status < 100u) {
        uint32_t left = pending - sent;
        packet.type = CAMERA_LINK_FRAME;
        packet.frame = frame_sequence;
        packet.offset = sent;
        packet.length = (uint16_t)(left > CAMERA_LINK_PAYLOAD ? CAMERA_LINK_PAYLOAD : left);
        packet.flags = (left == packet.length ? CAMERA_LINK_LAST : 0) |
                       (hub_active && active_slot==2 ? CAMERA_LINK_SECOND_PORT : 0);
        packet.data = jpeg + sent;
    } else {
        packet.type = CAMERA_LINK_STATUS;
        packet.flags = state;
        camera_write_u16(data, mode.width);
        camera_write_u16(data + 2, mode.height);
        camera_write_u32(data + 4, mode.interval);
        packet.data = data;
        packet.length = sizeof data;
        camera_write_u16(data+12,host.device.DevDesc.idVendor);
        camera_write_u16(data+14,host.device.DevDesc.idProduct);
        data[16]=host.device.DevDesc.bDeviceClass?host.device.DevDesc.bDeviceClass:
                 host.device.CfgDesc.Itf_Desc[0].bInterfaceClass;
        data[17]=host.device.speed;
        if (hub_active) {
            data[8]=hub_ports;data[10]=active_slot;
            for (unsigned slot=0;slot<HUB_CAMERA_PORTS;++slot)
                if (slot_ports[slot]) data[9]|=(uint8_t)(1u<<slot);
            data[11]=1;
            camera_write_u16(data+18,child.device.DevDesc.idVendor);
            camera_write_u16(data+20,child.device.DevDesc.idProduct);
            data[22]=child.device.CfgDesc.Itf_Desc[0].bInterfaceClass;data[23]=child_phase;
            packet.frame=hub_selection_generation;packet.length=sizeof data;
        }
        last_status = now;
    }
    camera_link_encode(tx, &packet);
    HAL_GPIO_WritePin(ROBOT_STM_CAMERA_SPI_CS_PORT, ROBOT_STM_CAMERA_SPI_CS_PIN, GPIO_PIN_RESET);
    ++spi_attempts;
    HAL_StatusTypeDef exchanged = HAL_SPI_TransmitReceive(&spi, tx, rx, sizeof tx, 4);
    HAL_GPIO_WritePin(ROBOT_STM_CAMERA_SPI_CS_PORT, ROBOT_STM_CAMERA_SPI_CS_PIN, GPIO_PIN_SET);
    if (exchanged == HAL_OK && camera_link_decode(rx, &response) &&
        response.type == CAMERA_LINK_COMMAND && response.length == 0) {
        ++spi_acks;
        enabled = (response.flags & 1u) != 0;
        requested_port=(response.flags&CAMERA_LINK_SECOND_PORT)?2:1;
        requested_quality=(response.flags>>CAMERA_QUALITY_SHIFT)&CAMERA_QUALITY_MASK;
        if (requested_quality>CAMERA_QUALITY_HIGH) requested_quality=CAMERA_QUALITY_LOW;
        request_generation=response.frame;
        last_command = now;
        if (packet.type == CAMERA_LINK_FRAME) {
            sent += packet.length;
            if (sent == pending) sent = pending = 0;
        }
    } else {
        /* A camera frame is disposable. Restart cleanly after a broken exchange. */
        sent = pending = 0;
    }
}
void camera_f407_init(void)
{
    debug_uart_init();
    spi_ok = spi_init();
    host_ok = USBH_Init(&host, host_event, 0) == USBH_OK &&
              USBH_RegisterClass(&host, &video) == USBH_OK && USBH_Start(&host) == USBH_OK;
    if (!host_ok) state = CAMERA_USB_ERROR;
}
void camera_f407_poll(void)
{
    if (host_ok) {
        if (host.gState==HOST_CHECK_CLASS)
            host.pClass[0]=host.device.CfgDesc.Itf_Desc[0].bInterfaceClass==9?&hub:&video;
        USBH_Process(&host);
        if (host.gState == HOST_ABORT_STATE && state == CAMERA_USB_ENUMERATING)
            state = CAMERA_USB_UNSUPPORTED;
    }
    spi_poll(HAL_GetTick());
    debug_poll(HAL_GetTick());
}
uint16_t camera_f407_diag(uint16_t *attempts, uint16_t *acks)
{
    *attempts = spi_attempts;
    *acks = spi_acks;
    return (uint16_t)(state << 4) |
           (spi_ok ? 1u : 0u) |
           (HAL_GPIO_ReadPin(ROBOT_STM_CAMERA_SPI_READY_PORT, ROBOT_STM_CAMERA_SPI_READY_PIN) == GPIO_PIN_SET ? 2u : 0u) |
           (host_ok ? 4u : 0u) |
           (camera_usb_attached() ? 8u : 0u);
}
