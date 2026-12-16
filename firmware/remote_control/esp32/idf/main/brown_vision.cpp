#include "brown_vision.h"
#include "brown_detection.h"
#include "camera_image.h"
#include "esp32s3/rom/tjpgd.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "camera_link_esp.h"
#include "third_party/jpge/jpge.h"
#include <atomic>
#include <string.h>

namespace {
constexpr size_t pixels=320u*240u,max_jpeg=60u*1024u;
uint8_t *rgb,*mask,*temporary,*encoded,*work;
uint32_t *queue;
SemaphoreHandle_t stats_lock;
brown_vision_stats_t stats{};
brown_confirmation_t confirmation{};
rc_visual_center_t center{};
std::atomic<unsigned> requested_camera{0};
SemaphoreHandle_t image_lock;
uint8_t *worker_input,*latest_jpeg;
size_t latest_length;
uint32_t latest_sequence,latest_source_ms;
unsigned latest_camera;
std::atomic<unsigned> epoch{0};
unsigned latest_epoch;
// One independent display buffer. Never queue old frames behind a slow encoder.
struct Display {
    uint8_t *rgb,*mask,*scratch;
    unsigned width,height,camera,epoch;
    uint32_t sequence,source_ms;
    brown_result_t found;
    bool aligned;
} display{};
SemaphoreHandle_t display_free,display_ready;
uint32_t encoded_count,annotated_count,encode_errors;
camera_image_stats_t display_stats{};
bool prepared;
unsigned display_epoch,stats_epoch;
bool worker_started;
struct Decode {const uint8_t *input;size_t length,offset;unsigned width,height;};
UINT input(JDEC *decoder,BYTE *out,UINT wanted) {
    auto *d=static_cast<Decode*>(decoder->device);
    size_t count=d->length-d->offset;if(count>wanted)count=wanted;
    if(out && count)memcpy(out,d->input+d->offset,count);
    d->offset+=count;return static_cast<UINT>(count);
}
UINT output(JDEC *decoder,void *data,JRECT *rect) {
    auto *d=static_cast<Decode*>(decoder->device);
    // Both Hub cameras feed the same oriented pixels to detection and
    // drawing. LAN and cloud keep their existing per-view transforms.
    return camera_image_tile_180(rgb,d->width,d->height,static_cast<const uint8_t*>(data),
                                 rect->left,rect->top,rect->right,rect->bottom)?1u:0u;
}
class Stream : public jpge::output_stream {
public:
    size_t length=0;
    bool put_buf(const void *p,int n) override {
        if(n<0||(size_t)n>max_jpeg-length)return false;
        if(n)memcpy(encoded+length,p,(size_t)n);
        length+=(size_t)n;return true;
    }
    jpge::uint get_size() const override {return (jpge::uint)length;}
};
bool allocate() {
    if(!rgb)rgb=(uint8_t*)heap_caps_malloc(3*pixels,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!mask)mask=(uint8_t*)heap_caps_malloc(pixels,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!temporary)temporary=(uint8_t*)heap_caps_malloc(pixels,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!queue)queue=(uint32_t*)heap_caps_malloc(pixels*sizeof(uint32_t),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!display.rgb)display.rgb=(uint8_t*)heap_caps_malloc(3*pixels,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!display.mask)display.mask=(uint8_t*)heap_caps_malloc(pixels,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!display.scratch)display.scratch=(uint8_t*)heap_caps_malloc(3*pixels,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!encoded)encoded=(uint8_t*)heap_caps_malloc(max_jpeg,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!work)work=(uint8_t*)heap_caps_malloc(8192,MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
    return rgb&&mask&&temporary&&queue&&encoded&&work&&display.rgb&&display.mask&&display.scratch;
}
void record(brown_vision_stats_t value,unsigned session) {
    value.center=center;
    xSemaphoreTake(stats_lock,portMAX_DELAY);stats=value;stats_epoch=session;xSemaphoreGive(stats_lock);
}
void yield_image(void *) { vTaskDelay(pdMS_TO_TICKS(1)); }
void invalidate_center() {center.valid=false;center.streak=0;}
void draw_reference(uint8_t *rgb,unsigned w,unsigned h,bool centered) {
    for(unsigned y=0;y<h;y++) {
        unsigned value=(y/4u)%2u?40u:230u;
        const unsigned raw_reference_x2=2u*w-rc_visual_reference_x2(w);
        for(unsigned x=(raw_reference_x2-1u)/2u;x<=raw_reference_x2/2u;x++) {
            uint8_t *p=rgb+3u*((size_t)y*w+x);
            p[0]=(uint8_t)(centered?0:value);p[1]=(uint8_t)(centered?255:value);p[2]=p[0];
        }
    }
}
}
extern "C" void brown_vision_stats(brown_vision_stats_t *out) {
    if(!out)return;
    if(!stats_lock){*out={};return;}
    xSemaphoreTake(stats_lock,portMAX_DELAY);
    *out=stats;
    if(stats_epoch!=epoch.load()) {
        out->frame_valid=false;out->detection_valid=false;
        out->center={};out->camera=0;out->width=out->height=out->candidates=0;
    }
    out->display_encoded=encoded_count;out->annotated=annotated_count;out->encode_errors=encode_errors;
    out->image_prepared=prepared && display_epoch==epoch.load();
    if(out->image_prepared)out->image=display_stats;
    xSemaphoreGive(stats_lock);
}
static bool analyze(uint8_t *jpeg,size_t *length,size_t capacity,unsigned slot,uint32_t sequence,uint32_t source_ms,unsigned session) {
    if(!jpeg||!length||!*length||*length>capacity||slot>1)return false;
    const uint32_t start=(uint32_t)(esp_timer_get_time()/1000);
    brown_vision_stats_t next{};brown_vision_stats(&next);
    next.last_at_ms=start;next.source_at_ms=source_ms;next.frame_valid=false;
    next.detection_valid=false;next.last_frame=sequence;next.camera=(uint8_t)(slot+1);
    next.candidates=0;next.x=next.y=next.w=next.h=0;
    next.centroid_x_q8=next.centroid_y_q8=0;next.boundary_support=0;
    next.reliable=false;next.ambiguous=false;next.incomplete=0;
    next.horizontal_support=0;next.horizontal_reliable=false;next.clipped_horizontal=next.clipped_vertical=false;
    next.image={};next.image_prepared=false;
    next.width=next.height=next.source_width=next.source_height=0;
    if(!allocate()){invalidate_center();next.allocation_errors++;record(next,session);return false;}
    Decode context{jpeg,*length,0,0,0};JDEC decoder{};
    JRESULT error=jd_prepare(&decoder,input,work,8192,&context);
    unsigned scale=0;
    if(error==JDR_OK) {
        while(scale<3 && ((decoder.width>>scale)>320u||(decoder.height>>scale)>240u))scale++;
        context.width=decoder.width>>scale;context.height=decoder.height>>scale;
        if(context.width<3||context.width>320||context.height<3||context.height>240)error=JDR_PAR;
        else error=jd_decomp(&decoder,output,(BYTE)scale);
    }
    if(error!=JDR_OK){invalidate_center();next.decode_errors++;record(next,session);return false;}
    next.source_width=decoder.width;next.source_height=decoder.height;
    next.width=(uint16_t)context.width;next.height=(uint16_t)context.height;
    brown_result_t found{};
    if(!brown_detect(rgb,context.width,context.height,true,mask,temporary,queue,pixels,&found)) {
        invalidate_center();next.decode_errors++;record(next,session);return false;
    }
    if(epoch.load()!=session)return false;
    brown_confirm(&confirmation,&found,slot,sequence,start);
    rc_visual_center_observe(&center,&found,context.width,context.height,slot+1u,sequence,source_ms);
    next.processed++;next.candidates=(uint8_t)found.count;next.ambiguous=found.ambiguous;
    if(found.ambiguous)next.incomplete=BROWN_INCOMPLETE_AMBIGUOUS;
    if(found.count && !found.ambiguous) {
        next.x=found.boxes[0].x;next.y=found.boxes[0].y;next.w=found.boxes[0].w;next.h=found.boxes[0].h;
        next.centroid_x_q8=found.boxes[0].centroid_x_q8;next.centroid_y_q8=found.boxes[0].centroid_y_q8;
        next.reliable=found.boxes[0].reliable;next.incomplete=found.boxes[0].incomplete;next.boundary_support=found.boxes[0].boundary_support;
        next.horizontal_support=found.boxes[0].horizontal_support;next.horizontal_reliable=found.boxes[0].horizontal_reliable;
        next.clipped_horizontal=found.boxes[0].clipped_horizontal;next.clipped_vertical=found.boxes[0].clipped_vertical;
    }
    // Publish observations with the ORIGINAL capture time. No waiting for
    // denoise, markup, JPEG or the network. A failed decode never means blank.
    next.frame_valid=true;
    next.detection_valid=found.count==1u && !found.ambiguous;
    next.process_ms=(uint32_t)(esp_timer_get_time()/1000)-start;
    record(next,session);
    if(xSemaphoreTake(display_free,0)==pdTRUE) {
        const size_t n=(size_t)context.width*context.height;
        memcpy(display.rgb,rgb,3u*n);memcpy(display.mask,mask,n);
        display.width=context.width;display.height=context.height;display.camera=slot+1;
        display.epoch=session;display.sequence=sequence;display.source_ms=source_ms;
        display.found=found;display.aligned=rc_visual_preview_aligned(&center,start);
        xSemaphoreGive(display_ready);
    }
    return true;
}
namespace {
void render_frame(const Display &frame) {
    if(frame.epoch!=epoch.load())return;
    const auto &context=frame;
    const auto &found=frame.found;
    uint8_t *rgb=frame.rgb;
    camera_image_stats_t image{};
    const bool filtered=camera_image_prepare_sliced(rgb,context.width,context.height,
        frame.scratch,3*pixels,&image,yield_image,nullptr);
    if(frame.camera==2u)draw_reference(rgb,context.width,context.height,frame.aligned);
    if(found.count && !found.ambiguous)brown_draw(rgb,context.width,context.height,&found,frame.mask);
    bool ok=true;
    /* Improve selected-camera video even when no target is found. Single
       generation of encoding after processing AND drawing; bounded output. */
    { // Always encode the oriented frame, even if the display filter was skipped.
        Stream stream;jpge::params parameters;parameters.m_quality=CAMERA_IMAGE_JPEG_QUALITY;parameters.m_subsampling=jpge::H1V1;
        jpge::jpeg_encoder encoder;
        ok=encoder.init(&stream,(int)context.width,(int)context.height,3,parameters);
        for(unsigned y=0;ok && y<context.height;y++) {
            ok=encoder.process_scanline(rgb+3u*y*context.width);
            if((y+1u)%8u==0u)yield_image(nullptr);
        }
        if(ok)ok=encoder.process_scanline(nullptr);
        encoder.deinit();
        ok=ok && stream.length<=max_jpeg && stream.length>4;
        if(frame.epoch!=epoch.load())return;
        if(ok) {
            xSemaphoreTake(image_lock,portMAX_DELAY);
            memcpy(latest_jpeg,encoded,stream.length);latest_length=stream.length;
            latest_sequence=frame.sequence;latest_source_ms=frame.source_ms;
            latest_camera=frame.camera;latest_epoch=frame.epoch;
            xSemaphoreGive(image_lock);
        }
        xSemaphoreTake(stats_lock,portMAX_DELAY);
        prepared=filtered;display_stats=image;display_epoch=frame.epoch;
        if(ok){encoded_count++;if(found.count && !found.ambiguous)annotated_count++;}
        else encode_errors++;
        xSemaphoreGive(stats_lock);
    }
}
void display_worker(void *) {
    for(;;) {
        xSemaphoreTake(display_ready,portMAX_DELAY);
        render_frame(display);
        xSemaphoreGive(display_free);
    }
}
void vision_worker(void *) {
    unsigned previous_camera=0,previous_epoch=0;uint32_t previous_sequence=0;bool seen=false;
    for(;;) {
        const TickType_t cycle_start=xTaskGetTickCount();
        const unsigned session=epoch.load(),camera=requested_camera.load();
        if(camera!=previous_camera || session!=previous_epoch) {
            previous_epoch=session;
            previous_camera=camera;seen=false;center={};confirmation={};
            brown_vision_stats_t next{};brown_vision_stats(&next);
            next.camera=(uint8_t)camera;next.candidates=0;next.reliable=false;next.ambiguous=false;
            next.horizontal_reliable=false;next.horizontal_support=0;next.clipped_horizontal=next.clipped_vertical=false;
            next.x=next.y=next.w=next.h=0;
            next.image={};next.image_prepared=false;
            next.width=next.height=next.source_width=next.source_height=0;
            next.frame_valid=false;next.last_frame=0;next.detection_valid=false;next.source_at_ms=0;next.last_at_ms=(uint32_t)(esp_timer_get_time()/1000);record(next,session);
            xSemaphoreTake(image_lock,portMAX_DELAY);latest_length=0;xSemaphoreGive(image_lock);
        }
        if(camera) {
            uint32_t sequence=0,age=0;
            size_t length=camera_spi_copy_with_age(camera-1u,worker_input,max_jpeg,&sequence,&age);
            if(length && (!seen || sequence!=previous_sequence)) {
                previous_sequence=sequence;seen=true;
                const uint32_t source_ms=(uint32_t)(esp_timer_get_time()/1000)-age;
                analyze(worker_input,&length,max_jpeg,camera-1u,sequence,source_ms,session);
            }
        }
        /* Bound CPU/PSRAM work; always consume the most recent source, never
           build a frame queue. Network and motor service keep their priorities. */
        const TickType_t elapsed=xTaskGetTickCount()-cycle_start;
        const TickType_t period=pdMS_TO_TICKS(camera?150u:20u);
        vTaskDelay(elapsed<period?period-elapsed:pdMS_TO_TICKS(20));
    }
}
}
extern "C" bool brown_vision_start(void) {
    if(worker_started)return true;
    if(!stats_lock)stats_lock=xSemaphoreCreateMutex();
    if(!stats_lock)return false;
    worker_input=(uint8_t*)heap_caps_malloc(max_jpeg,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    latest_jpeg=(uint8_t*)heap_caps_malloc(max_jpeg,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    image_lock=xSemaphoreCreateMutex();
    display_free=xSemaphoreCreateBinary();
    display_ready=xSemaphoreCreateBinary();
    TaskHandle_t renderer=nullptr;
    if(worker_input && latest_jpeg && image_lock && display_free && display_ready &&
       xTaskCreatePinnedToCore(display_worker,"vision_display",6144,nullptr,1,&renderer,0)==pdPASS &&
       xTaskCreatePinnedToCore(vision_worker,"local_vision",8192,nullptr,1,nullptr,1)==pdPASS) {
        xSemaphoreGive(display_free);worker_started=true;return true;
    }
    if(renderer)vTaskDelete(renderer);
    if(display_free)vSemaphoreDelete(display_free);
    if(display_ready)vSemaphoreDelete(display_ready);
    if(image_lock){vSemaphoreDelete(image_lock);image_lock=nullptr;}
    heap_caps_free(worker_input);heap_caps_free(latest_jpeg);worker_input=latest_jpeg=nullptr;return false;
}
extern "C" void brown_vision_select(unsigned camera) {
    camera=camera<=2u?camera:0u;
    if(requested_camera.exchange(camera)!=camera)epoch.fetch_add(1);
}
extern "C" bool brown_vision_selected(unsigned slot) {return worker_started && slot<2u && requested_camera.load()==slot+1u;}
extern "C" size_t brown_vision_copy_with_age(unsigned slot,uint8_t *jpeg,size_t capacity,uint32_t *sequence,uint32_t *age_ms) {
    if(age_ms)*age_ms=UINT32_MAX;
    if(!worker_started || slot>1u || !jpeg || !sequence || requested_camera.load()!=slot+1u ||
       xSemaphoreTake(image_lock,pdMS_TO_TICKS(5))!=pdTRUE)return 0;
    const uint32_t now=(uint32_t)(esp_timer_get_time()/1000);
    size_t length=latest_epoch==epoch.load() && latest_camera==slot+1u && now-latest_source_ms<RC_VISUAL_STILL_MS && latest_length<=capacity?latest_length:0;
    if(length){memcpy(jpeg,latest_jpeg,length);*sequence=latest_sequence;if(age_ms)*age_ms=now-latest_source_ms;}
    xSemaphoreGive(image_lock);return length;
}

extern "C" size_t brown_vision_copy(unsigned slot,uint8_t *jpeg,size_t capacity,uint32_t *sequence) {return brown_vision_copy_with_age(slot,jpeg,capacity,sequence,nullptr);}
