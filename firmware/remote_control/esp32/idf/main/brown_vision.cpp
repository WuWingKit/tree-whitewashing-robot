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
    if(!encoded)encoded=(uint8_t*)heap_caps_malloc(max_jpeg,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!work)work=(uint8_t*)heap_caps_malloc(8192,MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
    return rgb&&mask&&temporary&&queue&&encoded&&work;
}
void record(brown_vision_stats_t value) {
    value.center=center;
    xSemaphoreTake(stats_lock,portMAX_DELAY);stats=value;xSemaphoreGive(stats_lock);
}
void yield_image(void *) { vTaskDelay(pdMS_TO_TICKS(1)); }
void invalidate_center() {center.valid=false;center.streak=0;}
void draw_reference(unsigned w,unsigned h,bool centered) {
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
    xSemaphoreTake(stats_lock,portMAX_DELAY);*out=stats;xSemaphoreGive(stats_lock);
}
extern "C" bool brown_vision_annotate(uint8_t *jpeg,size_t *length,size_t capacity,unsigned slot,uint32_t sequence,uint32_t source_age_ms) {
    if(!jpeg||!length||!*length||*length>capacity||slot>1)return false;
    const uint32_t start=(uint32_t)(esp_timer_get_time()/1000);
    brown_vision_stats_t next{};brown_vision_stats(&next);
    next.last_at_ms=start;next.source_at_ms=start-source_age_ms;
    next.detection_valid=false;next.last_frame=sequence;next.camera=(uint8_t)(slot+1);
    next.candidates=0;next.x=next.y=next.w=next.h=0;
    next.centroid_x_q8=next.centroid_y_q8=0;next.boundary_support=0;
    next.reliable=false;next.ambiguous=false;next.incomplete=0;
    next.horizontal_support=0;next.horizontal_reliable=false;next.clipped_horizontal=next.clipped_vertical=false;
    next.image={};next.image_prepared=false;
    next.width=next.height=next.source_width=next.source_height=0;
    if(!allocate()){invalidate_center();next.allocation_errors++;record(next);return false;}
    Decode context{jpeg,*length,0,0,0};JDEC decoder{};
    JRESULT error=jd_prepare(&decoder,input,work,8192,&context);
    unsigned scale=0;
    if(error==JDR_OK) {
        while(scale<3 && ((decoder.width>>scale)>320u||(decoder.height>>scale)>240u))scale++;
        context.width=decoder.width>>scale;context.height=decoder.height>>scale;
        if(context.width<3||context.width>320||context.height<3||context.height>240)error=JDR_PAR;
        else error=jd_decomp(&decoder,output,(BYTE)scale);
    }
    if(error!=JDR_OK){invalidate_center();next.decode_errors++;record(next);return false;}
    next.source_width=decoder.width;next.source_height=decoder.height;
    next.width=(uint16_t)context.width;next.height=(uint16_t)context.height;
    brown_result_t found{};
    if(!brown_detect(rgb,context.width,context.height,true,mask,temporary,queue,pixels,&found)) {
        invalidate_center();next.decode_errors++;record(next);return false;
    }
    brown_confirm(&confirmation,&found,slot,sequence,start);
    rc_visual_center_observe(&center,&found,context.width,context.height,slot+1u,sequence,start-source_age_ms);
    next.processed++;next.candidates=(uint8_t)found.count;next.ambiguous=found.ambiguous;
    if(found.ambiguous)next.incomplete=BROWN_INCOMPLETE_AMBIGUOUS;
    /* Detection has finished using queue. Reuse its 4 bytes/pixel as 3-byte
       display scratch, with no extra PSRAM or frame-history allocation. */
    next.image_prepared=camera_image_prepare_sliced(rgb,context.width,context.height,
        reinterpret_cast<uint8_t*>(queue),pixels*sizeof(uint32_t),&next.image,yield_image,nullptr);
    /* Keep the display's horizontal-center reference visible even before a
       target is found. Both detection and center decisions already finished. */
    if(slot==1u)draw_reference(context.width,context.height,rc_visual_centered(&center,start));
    bool ok=true;
    if(found.count && !found.ambiguous) {
        next.x=found.boxes[0].x;next.y=found.boxes[0].y;next.w=found.boxes[0].w;next.h=found.boxes[0].h;
        next.centroid_x_q8=found.boxes[0].centroid_x_q8;next.centroid_y_q8=found.boxes[0].centroid_y_q8;
        next.reliable=found.boxes[0].reliable;next.incomplete=found.boxes[0].incomplete;next.boundary_support=found.boxes[0].boundary_support;
        next.horizontal_support=found.boxes[0].horizontal_support;next.horizontal_reliable=found.boxes[0].horizontal_reliable;
        next.clipped_horizontal=found.boxes[0].clipped_horizontal;next.clipped_vertical=found.boxes[0].clipped_vertical;
        brown_draw(rgb,context.width,context.height,&found,mask);
    }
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
        if(ok && stream.length<=capacity && stream.length>4) {
            memcpy(jpeg,encoded,stream.length);*length=stream.length;next.display_encoded++;
            if(found.count && !found.ambiguous)next.annotated++;
        } else {invalidate_center();next.encode_errors++;ok=false;}
    }
    next.detection_valid=ok && found.count==1u && !found.ambiguous;
    next.process_ms=(uint32_t)(esp_timer_get_time()/1000)-start;record(next);return ok;
}
namespace {
void vision_worker(void *) {
    unsigned previous_camera=0;uint32_t previous_sequence=0;bool seen=false;
    for(;;) {
        const TickType_t cycle_start=xTaskGetTickCount();
        const unsigned camera=requested_camera.load();
        if(camera!=previous_camera) {
            previous_camera=camera;seen=false;center={};confirmation={};
            brown_vision_stats_t next{};brown_vision_stats(&next);
            next.camera=(uint8_t)camera;next.candidates=0;next.reliable=false;next.ambiguous=false;
            next.horizontal_reliable=false;next.horizontal_support=0;next.clipped_horizontal=next.clipped_vertical=false;
            next.x=next.y=next.w=next.h=0;
            next.image={};next.image_prepared=false;
            next.width=next.height=next.source_width=next.source_height=0;
            next.last_frame=0;next.detection_valid=false;next.source_at_ms=0;next.last_at_ms=(uint32_t)(esp_timer_get_time()/1000);record(next);
            xSemaphoreTake(image_lock,portMAX_DELAY);latest_length=0;xSemaphoreGive(image_lock);
        }
        if(camera) {
            uint32_t sequence=0,age=0;
            size_t length=camera_spi_copy_with_age(camera-1u,worker_input,max_jpeg,&sequence,&age);
            if(length && (!seen || sequence!=previous_sequence)) {
                previous_sequence=sequence;seen=true;
                const uint32_t source_ms=(uint32_t)(esp_timer_get_time()/1000)-age;
                // A failed decode/encode leaves an unrotated source JPEG.
                // Drop it rather than briefly flipping the live stream back.
                if(brown_vision_annotate(worker_input,&length,max_jpeg,camera-1u,sequence,age) &&
                   requested_camera.load()==camera) {
                    xSemaphoreTake(image_lock,portMAX_DELAY);
                    memcpy(latest_jpeg,worker_input,length);latest_length=length;latest_sequence=sequence;
                    latest_source_ms=source_ms;latest_camera=camera;
                    xSemaphoreGive(image_lock);
                }
            }
        }
        /* Bound CPU/PSRAM work; always consume the most recent source, never
           build a frame queue. Network and motor service keep their priorities. */
        const TickType_t elapsed=xTaskGetTickCount()-cycle_start;
        const TickType_t period=pdMS_TO_TICKS(camera?333u:20u);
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
    if(worker_input && latest_jpeg && image_lock &&
       xTaskCreatePinnedToCore(vision_worker,"local_vision",8192,nullptr,1,nullptr,1)==pdPASS) {
        worker_started=true;return true;
    }
    if(image_lock){vSemaphoreDelete(image_lock);image_lock=nullptr;}
    heap_caps_free(worker_input);heap_caps_free(latest_jpeg);worker_input=latest_jpeg=nullptr;return false;
}
extern "C" void brown_vision_select(unsigned camera) {
    requested_camera.store(camera<=2u?camera:0u);
}
extern "C" bool brown_vision_selected(unsigned slot) {return worker_started && slot<2u && requested_camera.load()==slot+1u;}
extern "C" size_t brown_vision_copy_with_age(unsigned slot,uint8_t *jpeg,size_t capacity,uint32_t *sequence,uint32_t *age_ms) {
    if(age_ms)*age_ms=UINT32_MAX;
    if(!worker_started || slot>1u || !jpeg || !sequence || requested_camera.load()!=slot+1u ||
       xSemaphoreTake(image_lock,pdMS_TO_TICKS(5))!=pdTRUE)return 0;
    const uint32_t now=(uint32_t)(esp_timer_get_time()/1000);
    size_t length=latest_camera==slot+1u && now-latest_source_ms<=1500u && latest_length<=capacity?latest_length:0;
    if(length){memcpy(jpeg,latest_jpeg,length);*sequence=latest_sequence;if(age_ms)*age_ms=now-latest_source_ms;}
    xSemaphoreGive(image_lock);return length;
}

extern "C" size_t brown_vision_copy(unsigned slot,uint8_t *jpeg,size_t capacity,uint32_t *sequence) {return brown_vision_copy_with_age(slot,jpeg,capacity,sequence,nullptr);}
