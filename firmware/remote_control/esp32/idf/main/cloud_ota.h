#include "ota_feedback.h"
struct OtaJob {
    char id[33], sha[65];
    uint32_t size, received;
    bool stm32;
};
struct OtaTrial {
    char id[33];
    uint32_t address;
};
QueueHandle_t otaOffers=nullptr;
OtaJob maintenanceJob{};
OtaTrial trial{};
bool bootTrial=false;
uint32_t cloudOtaCheckedAt=0;
// The S3 can run out of internal TLS memory on a third simultaneous
// handshake. Only pushTask may close its own HTTPS handle. Leave the
// command link alive and request the upload buffer only during maintenance.
enum { PUSH_RUNNING, PUSH_YIELD, PUSH_IDLE };
std::atomic<unsigned> otaPushState{PUSH_RUNNING};
struct OtaTlsWindow {
    OtaTlsWindow() {
        otaPushState.store(PUSH_YIELD);
        const uint32_t start=millis();
        while(otaPushState.load()!=PUSH_IDLE && fresh(millis(),start,1600)) {
            sendFrame(RC_STOP);
            receiveSTM();
            delay(10);
        }
    }
    ~OtaTlsWindow() {otaPushState.store(PUSH_RUNNING);}
};
char finishedOta[33]={};
uint32_t otaOffered=0,otaTaken=0;
unsigned otaGate=0;

bool lowerHex(const char *text, size_t length) {
    return text && strlen(text)==length &&
           strspn(text,"0123456789abcdef")==length;
}

void takeOtaOffer(const cJSON *offer) {
    if(!otaOffers || !cJSON_IsObject(offer)) return;
    const char *id=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(offer,"id"));
    const char *hash=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(offer,"sha256"));
    const int size=field(offer,"size",0,4096,0x140000);
    const char *target=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(offer,"target"));
    const bool stm32=target && !strcmp(target,"stm32");
    if(!size || !lowerHex(id,32) || !lowerHex(hash,64) ||
       (target && !stm32 && strcmp(target,"esp32")) ||
       (stm32 && size>2*STM32_APP_MAX+STM32_OTA_HEADER_SIZE)) return;
    OtaJob job{};
    memcpy(job.id,id,sizeof job.id);memcpy(job.sha,hash,sizeof job.sha);
    job.size=(uint32_t)size;job.received=millis();job.stm32=stm32;
    xQueueOverwrite(otaOffers,&job);
    ++otaOffered;
}

void readOtaTrial() {
    size_t size=sizeof trial;
    bootTrial=settings && nvs_get_blob(settings,"ota-trial",&trial,&size)==ESP_OK &&
              size==sizeof trial && trial.id[32]=='\0' && lowerHex(trial.id,32);
    if(bootTrial && esp_ota_get_running_partition()->address==trial.address)
        otaFromCloud=otaLocked=true;
}

void clearOtaTrial() {
    if(settings && nvs_erase_key(settings,"ota-trial")==ESP_OK) nvs_commit(settings);
    bootTrial=false;
    if(otaFromCloud) otaFromCloud=otaLocked=false;
}

int reportOta(const char *id,const char *phase,const char *error=nullptr) {
    String path=String("/api/v1/device/ota/")+id;
    String body=String("{\"phase\":\"")+phase+"\"";
    if(error) body+=String(",\"error\":\"")+error+"\"";
    body+="}";
    auto h=client();
    if(!h) return 0;
    const int status=request(h,path.c_str(),"application/json",body.c_str(),body.length());
    esp_http_client_cleanup(h);
    return status;
}

bool cloudOutputsStopped() {
    return ota_refresh_stopped([](){return millis();},[](){sendFrame(RC_STOP);},[](){
        receiveSTM();
        return mcuLive() && !mcuArmed && !mcuEstop && !mcuLeft && !mcuRight &&
               upperMaintenanceReady() && !testBusy();
    },[](){delay(2);});
}

const char *writeOta(const OtaJob &job,const esp_partition_t *partition) {
    if(!partition || job.size>partition->size) return "OTA slot too small";
    auto h=client();
    if(!h) return "HTTPS unavailable";
    const String url=baseUrl+"/api/v1/device/ota/"+job.id;
    esp_http_client_set_url(h,url.c_str());
    const char *error="HTTPS download did not start";
    esp_ota_handle_t handle=0;
    bool writing=false;
    mbedtls_sha256_context digest;
    mbedtls_sha256_init(&digest);
    if(esp_http_client_open(h,0)==ESP_OK &&
       esp_http_client_fetch_headers(h)==job.size &&
       esp_http_client_get_status_code(h)==200) {
        uint8_t buffer[2048];
        char hash[65];
        uint32_t received=0;
        const uint32_t started=millis();
        rc_ota_marker_t scan{};
        static const char cloudMarker[]="TREE_V42_ESP32_CLOUD_OTA_V1";
        unsigned markerMatched=0;
        bool markerSeen=false;
        error="OTA image write failed";
        if(esp_ota_begin(partition,job.size,&handle)==ESP_OK) {
            writing=true;
            if(mbedtls_sha256_starts_ret(&digest,0)==0) {
                error=nullptr;
                while(received<job.size) {
                    sendFrame(RC_STOP);
                    if(!cloudOutputsStopped() || !fresh(millis(),started,70000)) {
                        error="Vehicle stop not confirmed or download expired";break;
                    }
                    const size_t remaining=job.size-received;
                    const size_t amount=min(remaining,sizeof buffer);
                    const int got=received?esp_http_client_read(h,(char*)buffer,amount):
                                          esp_http_client_read_response(h,(char*)buffer,amount);
                    if(got<=0 || (size_t)got>remaining) {error="Firmware download interrupted";break;}
                    if(!received && !rc_ota_header_valid(buffer,(size_t)got)) {error="Wrong ESP32 image header";break;}
                    rc_ota_scan_marker(&scan,buffer,(size_t)got);
                    for(int i=0;i<got && !markerSeen;++i) {
                        if(buffer[i]!=(uint8_t)cloudMarker[markerMatched]) markerMatched=0;
                        if(buffer[i]==(uint8_t)cloudMarker[markerMatched]) ++markerMatched;
                        markerSeen=markerMatched==sizeof cloudMarker-1;
                    }
                    if(mbedtls_sha256_update_ret(&digest,buffer,got)!=0 ||
                       esp_ota_write(handle,buffer,got)!=ESP_OK) {error="OTA image write failed";break;}
                    received+=(uint32_t)got;
                }
                uint8_t raw[32];
                if(!error && (!scan.seen || !markerSeen || !esp_http_client_is_complete_data_received(h) ||
                   mbedtls_sha256_finish_ret(&digest,raw)!=0)) error="Firmware image incomplete or incompatible";
                if(!error) {
                    for(unsigned i=0;i<sizeof raw;++i) snprintf(hash+2*i,3,"%02x",raw[i]);
                    if(strcmp(hash,job.sha)) error="Firmware SHA-256 mismatch";
                }
            }
            if(!error) {
                error=esp_ota_end(handle)==ESP_OK?nullptr:"ESP32 image validation failed";
                writing=false;
            }
        }
    }
    if(writing) esp_ota_abort(handle);
    mbedtls_sha256_free(&digest);
    esp_http_client_cleanup(h);
    return error;
}

#include "stm32_cloud_ota.h"

void cloudOtaTick(uint32_t now) {
    if(bootTrial) {
        if(fresh(now,cloudOtaCheckedAt,2000)) return;
        cloudOtaCheckedAt=now;
        const auto *running=esp_ota_get_running_partition();
        if(running->address!=trial.address) {
            if(network()) {
                OtaTlsWindow window;
                const int result=reportOta(trial.id,"failed","ESP32 rolled back to previous firmware");
                if(result==204 || result==404) clearOtaTrial();
            }
        } else if(lastPollHttp.load()==200 && lastTelemetryHttp.load()==204 && mcuLive() && !mcuArmed &&
                  !mcuLeft && !mcuRight && upperLive() && !mcuUpperMask && testLive() && !testBusy()) {
            esp_ota_img_states_t state;
            if(esp_ota_get_state_partition(running,&state)==ESP_OK &&
               (state==ESP_OTA_IMG_VALID || (state==ESP_OTA_IMG_PENDING_VERIFY &&
                esp_ota_mark_app_valid_cancel_rollback()==ESP_OK))) {
                OtaTlsWindow window;
                if(!cloudOutputsStopped()) return;
                const int result=reportOta(trial.id,"confirmed");
                if(result==204 || result==404) clearOtaTrial();
            }
        } else if(now>=60000u) {
            esp_ota_img_states_t state;
            if(esp_ota_get_state_partition(running,&state)==ESP_OK && state==ESP_OTA_IMG_PENDING_VERIFY)
                esp_ota_mark_app_invalid_rollback_and_reboot();
        }
        return;
    }
    OtaJob offer{};
    const bool offered=!otaFromCloud && otaOffers && xQueueReceive(otaOffers,&offer,0)==pdTRUE;
    if(offered){
        ++otaTaken;
        otaGate=(authorized?1:0)|(!otaLocked?2:0)|(!token?4:0)|(!lanPreviewActive()?8:0)|
                (!applied.grant?16:0)|(!sprayMaintenanceBlocked()?32:0)|
                (ota_offer_fresh([](){return millis();},offer.received)?64:0)|(strcmp(offer.id,finishedOta)?128:0);
    }
    if(offered &&
       strcmp(offer.id,finishedOta) && ota_offer_fresh([](){return millis();},offer.received) &&
       authorized && !otaLocked && !token && !lanPreviewActive() && !applied.grant && !sprayMaintenanceBlocked()) {
        maintenanceJob=offer;
        otaFromCloud=otaLocked=true;otaPreparedAt=now;
        stopAll();sensorBeginMaintenance();
        return;
    }
    if(!otaFromCloud || fresh(now,otaPreparedAt,500)) return;
    const bool stopped=cloudOutputsStopped() && sensorMaintenanceReady();
    if(!stopped && fresh(now,otaPreparedAt,8000)) return;
    OtaTlsWindow window;
    const bool ready=stopped && cloudOutputsStopped();
    if(maintenanceJob.stm32) {
        const char *error=ready?updateStm32(maintenanceJob):"STM32 or camera stop not confirmed";
        memcpy(finishedOta,maintenanceJob.id,sizeof finishedOta);
        if(error) reportOta(maintenanceJob.id,"failed",error);
        otaFromCloud=otaLocked=false;
        return;
    }
    const auto *partition=esp_ota_get_next_update_partition(nullptr);
    const char *error=ready?writeOta(maintenanceJob,partition):"STM32 or camera stop not confirmed";
    if(!error) {
        OtaTrial saved{};
        memcpy(saved.id,maintenanceJob.id,sizeof saved.id);saved.address=partition->address;
        if(nvs_set_blob(settings,"ota-trial",&saved,sizeof saved)!=ESP_OK || nvs_commit(settings)!=ESP_OK) {
            error="Could not store OTA recovery state";
        } else if(reportOta(saved.id,"rebooting")!=204 || esp_ota_set_boot_partition(partition)!=ESP_OK) {
            error="Could not activate verified firmware";
        } else {
            stopAll();ESP.restart();
        }
        clearOtaTrial();
    }
    memcpy(finishedOta,maintenanceJob.id,sizeof finishedOta);
    reportOta(maintenanceJob.id,"failed",error);
    otaFromCloud=otaLocked=false;
}
