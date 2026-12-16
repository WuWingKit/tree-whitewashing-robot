#pragma once
#include <atomic>
#include <utility>
#include "control_recovery.h"
#include "stream_recovery.h"
#include "control_trace.h"
#include <time.h>
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_transport_ssl.h"
#include "esp_transport_ws.h"
#include "nvs.h"
#include "cJSON.h"
#include "hotspot_internet.h"
extern "C" {
#include "camera_link_esp.h"
#include "src/camera_link.h"
#include "brown_vision.h"
#include "src/brown_profile.h"
}

namespace cloud {
constexpr unsigned uartFresh=350, maxRtt=180, maxJpeg=60u*1024u;
struct BenchMessage {
    uint32_t key, leaseUntil, id, commandUntil;
    int op, arg;
};
struct Command {
    BenchMessage bench;
    uint32_t grant, deadline, jogId, stationEpoch, wireEpoch;
    int left, right, upper, mode, value, camera, holdMode, holdValue;
    uint32_t mixUntil;
    int mixRev,mixOn;
    bool stale;
};
nvs_handle_t settings=0;
String baseUrl, auth, wifiName, wifiPassword;
QueueHandle_t incoming=nullptr;
SemaphoreHandle_t snapshotLock=nullptr;
String snapshot;
std::atomic<bool> reportUrgent{false};
bool controlChanged=false;
uint32_t armAckMs=0,armTimeouts=0;
String scanSsid;
bool scanPending=false;
std::atomic<int> activeCamera{0};
std::atomic<bool> localBusy{false}, usingWs{false};
std::atomic<unsigned> controlRtt{0}, lateReplies{0}, linkDrops{0}, framePostMs{0};
std::atomic<uint32_t> wireEpoch{0};
std::atomic<bool> benchTelemetryFast{false};
std::atomic<int> lastPollHttp{0},lastTelemetryHttp{0};
std::atomic<int> lastFrameHttp{0};
std::atomic<uint32_t> uploadResets{0};
std::atomic<uint32_t> stationEpoch{0};
std::atomic<unsigned> lastDisconnectReason{0};
uint32_t staRetries=0, lastStaRetry=0, transportHealthyAt=0;
bool authorized=false, waitingArm=false, workersReady=false;
uint32_t bootId=0;
uint32_t armAt=0, rejectedGrant=0, lastJog=0, lastSnapshot=0, cameraAt=0;
uint16_t cloudArmSeq=0;
uint8_t actuatorHoldMode=0;
int actuatorHoldValue=0;
const char *jogPhase="idle";
Command applied{};
uint32_t benchKey=0,benchToken=0,benchLeaseUntil=0,benchReceiptId=0,benchReceiptAt=0;
uint16_t benchReceiptSeq=0;
int benchReceiptCode=0;

bool benchOwned() {
    return benchKey && ((sprayToken && sprayToken==benchToken) || sprayAutomatic() || sprayStopPending);
}


bool fresh(uint32_t now,uint32_t then,unsigned cap) {return now-then<cap;}
bool before(uint32_t now,uint32_t until) {return (int32_t)(until-now)>0;}
bool network() {return WiFi.status()==WL_CONNECTED && time(nullptr)>1700000000;}

void onStationEvent(arduino_event_id_t event,arduino_event_info_t info) {
    switch (event) {
    case ARDUINO_EVENT_WIFI_STA_DISCONNECTED:
        lastDisconnectReason.store(info.wifi_sta_disconnected.reason);
        [[fallthrough]];
    case ARDUINO_EVENT_WIFI_STA_STOP:
    case ARDUINO_EVENT_WIFI_STA_LOST_IP:
    case ARDUINO_EVENT_WIFI_STA_GOT_IP:
        ++stationEpoch;
        break;
    default:
        break;
    }
}

void benchTick(const BenchMessage *message,uint32_t now) {
    if(message && benchKey && message->key==benchKey && message->leaseUntil && before(now,message->leaseUntil))
        benchLeaseUntil=message->leaseUntil;
    if(benchKey && benchToken && sprayToken==benchToken) {
        if(!authorized || !before(now,benchLeaseUntil)) {
            if(!sprayAutomatic()) sprayCancelLease();
        } else if(!sprayAutomatic()) {
            sprayWebAt=now;
        }
    }
    if(!benchOwned()) benchKey=benchToken=0;
    if(!message || !message->id || message->id==benchReceiptId ||
       !before(now,message->commandUntil)) return;
    benchReceiptId=message->id;benchReceiptAt=now;benchReceiptSeq=0;benchReceiptCode=409;
    if(message->op==0) {
        if(benchOwned()) {
            sprayOperatorStop();
            sprayCancelLease();
            benchReceiptCode=202;
        }
        return;
    }
    if(!authorized || otaLocked || scanPending || !message->key || !message->leaseUntil ||
       !before(now,message->leaseUntil)) return;
    if(message->op==RC_SPRAY_ENTER) {
        if(lanPreviewActive()) return;
        const SprayReceipt result=sprayCommand(message->op,message->arg,0,0);
        benchReceiptCode=result.code;benchReceiptSeq=result.seq;
        if(result.code==202) {
            benchKey=message->key;benchToken=sprayToken;benchLeaseUntil=message->leaseUntil;
        }
    } else if(benchOwned() && message->key==benchKey && sprayToken==benchToken) {
        const SprayReceipt result=sprayCommand(message->op,message->arg,benchToken,sprayWebSeq+1);
        benchReceiptCode=result.code;benchReceiptSeq=result.seq;
    }
}

void cancelGrant() {
    if (applied.grant) {
        rejectedGrant=applied.grant;
        controlChanged=true;
        control_trace.stage=CONTROL_IDLE;
    }
    applied={};waitingArm=false;lastJog=0;actuatorHoldMode=0;actuatorHoldValue=0;jogPhase="idle";
}

bool configValid(const cJSON *cfg) {
    const auto ssid=cJSON_GetObjectItemCaseSensitive(cfg,"ssid");
    const auto password=cJSON_GetObjectItemCaseSensitive(cfg,"wifi_password");
    const auto url=cJSON_GetObjectItemCaseSensitive(cfg,"url");
    const auto token=cJSON_GetObjectItemCaseSensitive(cfg,"device_token");
    if (!cJSON_IsString(ssid)||!cJSON_IsString(password)||!cJSON_IsString(url)||!cJSON_IsString(token)) return false;
    const String candidate=url->valuestring;
    if (!candidate.startsWith("https://") || candidate.length()<10 || candidate.length()>120 ||
        candidate.substring(8).indexOf('/')>=0 || candidate.indexOf('@')>=0 || candidate.indexOf('?')>=0 ||
        candidate.indexOf('#')>=0 || candidate.indexOf(' ')>=0) return false;
    if (!ssid->valuestring[0] || strlen(ssid->valuestring)>32 || strlen(password->valuestring)>63) return false;
    const size_t len=strlen(token->valuestring);
    return len>=24 && len<=160 && len==strspn(token->valuestring,"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_-");
}

void readConfig() {
    if (nvs_open("robot-cloud",NVS_READWRITE,&settings)!=ESP_OK) return;
    char saved[600];size_t size=sizeof saved;
    if (nvs_get_str(settings,"config",saved,&size)!=ESP_OK) return;
    cJSON *cfg=cJSON_Parse(saved);
    if (configValid(cfg)) {
        wifiName=cJSON_GetObjectItemCaseSensitive(cfg,"ssid")->valuestring;
        wifiPassword=cJSON_GetObjectItemCaseSensitive(cfg,"wifi_password")->valuestring;
        baseUrl=cJSON_GetObjectItemCaseSensitive(cfg,"url")->valuestring;
        auth=String("Bearer ")+cJSON_GetObjectItemCaseSensitive(cfg,"device_token")->valuestring;
    }
    cJSON_Delete(cfg);
}

bool console(const char *line) {
    if (!strncmp(line,"scan wifi ",10)) {
        const char *ssid=line+10;
        if (token || applied.grant || otaLocked || scanPending || !*ssid || strlen(ssid)>32) {
            Serial.println("WIFI_SCAN unavailable");return true;
        }
        scanSsid=ssid;
        WiFi.setAutoReconnect(false);
        if(WiFi.status()!=WL_CONNECTED) WiFi.disconnect(false,false);
        scanPending=WiFi.scanNetworks(true,false,false,240,0,scanSsid.c_str())==WIFI_SCAN_RUNNING;
        if(!scanPending) {
            WiFi.setAutoReconnect(true);
            if(baseUrl.length() && WiFi.status()!=WL_CONNECTED) WiFi.reconnect();
            Serial.println("WIFI_SCAN start_failed");
        }
        return true;
    }
    if (!strcmp(line,"allow remote")) {
        if (!workersReady || otaLocked) {
            Serial.println("Remote unavailable: configure Wi-Fi and HTTPS first");
        } else {
            if(!token) stopAll();
            authorized=true;
            Serial.println("Remote control allowed for this boot");
        }
        return true;
    }
    if (!strcmp(line,"stop remote")) {
        authorized=false;stopAll();
        Serial.println("Remote control locked");return true;
    }
    if (line[0]!='{') return false;
    cJSON *cfg=cJSON_Parse(line);
    if (cJSON_IsObject(cfg) && baseUrl.length() && auth.length() &&
        !cJSON_HasObjectItem(cfg,"url") && !cJSON_HasObjectItem(cfg,"device_token")) {
        cJSON_AddStringToObject(cfg,"url",baseUrl.c_str());
        cJSON_AddStringToObject(cfg,"device_token",auth.c_str()+7); // Keep existing Bearer token.
    }
    const bool valid=configValid(cfg);
    char *encoded=valid?cJSON_PrintUnformatted(cfg):nullptr;
    cJSON_Delete(cfg);
    if(encoded && settings && !otaLocked) {
        authorized=false;stopAll();
        const bool saved=nvs_set_str(settings,"config",encoded)==ESP_OK && nvs_commit(settings)==ESP_OK;
        cJSON_free(encoded);
        if(saved) {Serial.println("Cloud configuration saved");ESP.restart();return true;}
    } else {
        cJSON_free(encoded);
    }
    Serial.println("Cloud configuration rejected");return true;
}

// Read the already-produced camera counters in the main loop. Never touch SPI
// selection for LAN previews, local control, or during motion/maintenance.
void checkCloudCamera(cJSON *list) {
    static stream_recovery_t recovery{};
    static int previous=0;
    static unsigned frames=0, restarts=0;
    const int port=activeCamera.load();
    const int64_t now=esp_timer_get_time()/1000;
    if(!port || localBusy.load() || lanPreviewActive() || token || applied.grant ||
       mcuArmed || sprayOwnsControl() || otaLocked || !fresh(millis(),cameraAt,1500)) {
        previous=0;
        return;
    }
    cJSON *camera=cJSON_GetArrayItem(list,port-1);
    const auto *count=cJSON_GetObjectItemCaseSensitive(camera,"frames");
    const auto *quality=cJSON_GetObjectItemCaseSensitive(camera,"selected");
    if(!cJSON_IsNumber(count) || !cJSON_IsNumber(quality)) return;
    const bool streaming=cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(camera,"hub_detected")) &&
        cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(camera,"streaming")) &&
        quality->valueint==CAMERA_QUALITY_LOW;
    const unsigned current=(unsigned)count->valuedouble;
    if(previous!=port) {
        previous=port;frames=current;recovery={now,0,0};
    } else if(streaming && current!=frames) {
        frames=current;
        stream_frame(&recovery,now);
    } else if(stream_retry(&recovery,now,streaming)) {
        if(cameras_select(port-1,CAMERA_QUALITY_LOW)==ESP_OK) ++restarts;
    }
    cJSON_AddNumberToObject(camera,"stream_restarts",restarts);
}

bool captureSnapshot(bool urgent) {
    String trace;
    for(unsigned i=0;i<previous_control.count;i++) {
        if(i) trace+=',';
        trace+=String(previous_control.addresses[i]);
    }
    String report=String("{\"firmware\":\"")+FW_VERSION+"\""+
      ",\"boot_id\":"+String(bootId)+
      ",\"reset_reason\":"+String((int)esp_reset_reason())+
      ",\"control_diag\":{\"previous_stage\":"+String(previous_control.stage)+
      ",\"previous_valid\":"+(previous_control.magic?"true":"false")+
      ",\"pc\":"+String(previous_control.pc)+",\"cpu\":"+String(previous_control.cpu)+
      ",\"backtrace\":["+trace+"]"+
      ",\"ack_ms\":"+String(armAckMs)+",\"timeouts\":"+String(armTimeouts)+
      ",\"wss\":"+(usingWs.load()?"true":"false")+
      ",\"rtt_ms\":"+String(controlRtt.load())+",\"late\":"+String(lateReplies.load())+
      ",\"disconnects\":"+String(linkDrops.load())+",\"frame_post_ms\":"+String(framePostMs.load())+"}"+
      ",\"spray_owns_control\":"+(sprayOwnsControl() || sprayStopPending?"true":"false")+
      ",\"drive_max_duty\":"+String(driveLimit())+
      ",\"stm32_ota\":"+(stm32IapLive()&&mcuIapConfirmed?"true":"false")+
      ",\"stm32_slot\":"+String(stm32IapLive()?mcuIapSlot:0)+
      ",\"stm32_generation\":"+String(stm32IapLive()?mcuIapGeneration:0)+
      ",\"stm32_online\":"+(mcuLive()?"true":"false")+
      ",\"local_enable\":"+(authorized&&!otaLocked&&!scanPending?"true":"false")+
      ",\"lan_control\":"+((token || lanPreviewActive() || sprayMaintenanceBlocked() || benchOwned())?"true":"false")+
      ",\"estop\":"+(mcuEstop?"true":"false")+
      ",\"armed\":"+(applied.grant && mcuArmed && !waitingArm?"true":"false")+
      ",\"control_grant\":"+String(applied.grant)+",\"rejected_grant\":"+String(rejectedGrant)+
      ",\"jog\":{\"id\":"+String(lastJog)+",\"grant\":"+String(applied.grant)+",\"phase\":\""+jogPhase+"\"}"+
      ",\"cloud_ota\":true,\"spray_cloud\":true"+
      ",\"spray\":"+sprayJSON()+",\"spray_remote\":"+(benchOwned()?"true":"false")+
      ",\"spray_receipt\":{\"id\":"+String(benchReceiptId)+",\"code\":"+String(benchReceiptCode)+
      ",\"seq\":"+String(benchReceiptSeq)+"}"+
      ",\"rssi_dbm\":"+String(WiFi.RSSI())+
      ",\"network_health\":{\"command_http\":"+String(lastPollHttp.load())+
      ",\"telemetry_http\":"+String(lastTelemetryHttp.load())+
      ",\"frame_http\":"+String(lastFrameHttp.load())+
      ",\"upload_resets\":"+String(uploadResets.load())+
      ",\"station_epoch\":"+String(stationEpoch.load())+
      ",\"last_disconnect_reason\":"+String(lastDisconnectReason.load())+
      ",\"sta_retries\":"+String(staRetries)+"}"+
      ",\"hotspot_ipv4_sharing\":"+(hotspot::online.load()?"true":"false")+
      ",\"upper\":"+upperJSON()+",\"actuator_test\":"+testJSON()+
      ",\"tof\":"+sensorRangeJSON()+",\"encoders\":"+wheelStatusJSON()+",\"cameras\":";
    cJSON *list=cameras_json();
    if(list) checkCloudCamera(list);
    char *encoded=list?cJSON_PrintUnformatted(list):nullptr;
    report+=encoded?encoded:"[]";
    brown_vision_stats_t brown{};brown_vision_stats(&brown);
    report+=",\"brown_detection\":{\"algorithm\":\"brown-hsv-baseline\",\"profile\":\"" BROWN_PROFILE_ID "\",\"observation_only\":true,\"processed\":"+String(brown.processed)+
      ",\"annotated\":"+String(brown.annotated)+",\"decode_errors\":"+String(brown.decode_errors)+
      ",\"encode_errors\":"+String(brown.encode_errors)+",\"allocation_errors\":"+String(brown.allocation_errors)+
      ",\"camera\":"+String(brown.camera)+",\"candidates\":"+String(brown.candidates)+",\"process_ms\":"+String(brown.process_ms)+
      ",\"frame\":"+String(brown.last_frame)+",\"width\":"+String(brown.width)+",\"height\":"+String(brown.height)+
      ",\"bbox\":["+String(brown.x)+","+String(brown.y)+","+String(brown.w)+","+String(brown.h)+"]"+
      ",\"coordinate_frame\":\"raw_jpeg\",\"visible_only\":true,\"bbox_center\":["+String(brown.x+brown.w*.5f,2)+","+String(brown.y+brown.h*.5f,2)+"]"+
      ",\"mask_centroid\":["+String(brown.centroid_x_q8/256.f,2)+","+String(brown.centroid_y_q8/256.f,2)+"]"+
      ",\"outline_reliable\":"+(brown.reliable?"true":"false")+",\"ambiguous\":"+(brown.ambiguous?"true":"false")+
      ",\"incomplete_flags\":"+String(brown.incomplete)+",\"boundary_support_permille\":"+String(brown.boundary_support)+
      ",\"horizontal_reliable\":"+(brown.horizontal_reliable?String("true"):String("false"))+
      ",\"horizontal_support_permille\":"+String(brown.horizontal_support)+
      ",\"clipped_horizontal\":"+(brown.clipped_horizontal?String("true"):String("false"))+
      ",\"clipped_vertical\":"+(brown.clipped_vertical?String("true"):String("false"))+"}";
    report+=",\"image_processing\":{\"profile\":\"" CAMERA_IMAGE_PROFILE "\",\"display_only\":true,\"sensor_exposure_control\":false,\"temporal_filter\":false"+
      String(",\"prepared\":")+(brown.image_prepared?"true":"false")+",\"encoded\":"+String(brown.display_encoded)+
      ",\"source_width\":"+String(brown.source_width)+",\"source_height\":"+String(brown.source_height)+
      ",\"processed_width\":"+String(brown.width)+",\"processed_height\":"+String(brown.height)+
      ",\"source_white_clip_permille\":"+String(brown.image.white_clip_permille)+
      ",\"source_channel_clip_permille\":"+String(brown.image.channel_clip_permille)+
      ",\"source_mean_level\":"+String(brown.image.mean_level)+
      ",\"denoised_permille\":"+String(brown.image.denoised_permille)+
      ",\"highlight_compressed_permille\":"+String(brown.image.highlight_permille)+
      ",\"jpeg_quality\":"+String(CAMERA_IMAGE_JPEG_QUALITY)+
      ",\"cooperative_rows\":8,\"worker_core\":1,\"front_period_ms\":333,\"work_period_ms\":333}";
    const uint32_t centerNow=millis();
    const bool centerFresh=brown.camera==2 && activeCamera.load()==2 && rc_visual_center_fresh(&brown.center,centerNow);
    report+=",\"visual_center\":{\"working_camera\":2,\"observation_only\":"+(String("true"))+
      ",\"motion_enabled\":"+(String("false"))+
      ",\"coordinate_frame\":\"display_rotate180\",\"center_basis\":\"horizontal_bbox\",\"vertical_visibility_required\":false,\"band_permille\":"+String(RC_VISUAL_CENTER_BAND_PERMILLE)+
      ",\"required_frames\":"+String(RC_VISUAL_CENTER_FRAMES)+",\"streak\":"+String(brown.center.streak)+
      ",\"fresh\":"+(centerFresh?"true":"false")+",\"centered\":"+(centerFresh && rc_visual_centered(&brown.center,centerNow)?"true":"false")+
      ",\"true_center_known\":"+(centerFresh && brown.center.exact?String("true"):String("false"))+
      ",\"direction_only\":"+(centerFresh && brown.center.direction_only?String("true"):String("false"))+
      ",\"direction_sign\":"+String(centerFresh?brown.center.direction_sign:0)+
      ",\"center_kind\":\""+String(!centerFresh?"unavailable":brown.center.exact?"horizontal_bbox":"visible_estimate")+"\""+
      ",\"horizontal_error_permille\":"+(centerFresh?String(brown.center.error_permille):String("null"))+
      ",\"horizontal_error_px\":"+(centerFresh?String((2*(int)brown.center.width-2*(int)brown.center.box.x-(int)brown.center.box.w-(int)rc_visual_reference_x2(brown.center.width))*.5f,2):String("null"))+
      ",\"sample_age_ms\":"+(brown.center.seen?String(centerNow-brown.center.at_ms):String("null"))+"}";
    report+=",\"lan_visual_stop\":"+visionStatusJSON();
    report+="}";
    cJSON_free(encoded);cJSON_Delete(list);
    // Only exchange ownership under the mutex. Free the superseded report outside it.
    String old;
    if(!report.length() || xSemaphoreTake(snapshotLock,0)!=pdTRUE) return false;
    old=std::move(snapshot);
    snapshot=std::move(report);
    if(urgent) reportUrgent.store(true);
    xSemaphoreGive(snapshotLock);
    return true;
}

int field(const cJSON *root,const char *name,int fallback,int lower,int upperLimit) {
    const cJSON *value=cJSON_GetObjectItemCaseSensitive(root,name);
    if (!cJSON_IsNumber(value) || value->valuedouble!=value->valueint || value->valueint<lower || value->valueint>upperLimit) return fallback;
    return value->valueint;
}

esp_err_t onHttp(esp_http_client_event_t *event) {
    if (event->event_id==HTTP_EVENT_ON_DATA && event->user_data) {
        auto *response=static_cast<String*>(event->user_data);
        if (response->length()+event->data_len<=1024) response->concat((const char*)event->data,event->data_len);
    }
    return ESP_OK;
}

esp_http_client_handle_t client(String *response=nullptr) {
    esp_http_client_config_t cfg{};
    cfg.url=baseUrl.c_str();cfg.crt_bundle_attach=esp_crt_bundle_attach;cfg.timeout_ms=900;
    cfg.event_handler=onHttp;cfg.user_data=response;cfg.disable_auto_redirect=true;
    auto h=esp_http_client_init(&cfg);
    if (h) esp_http_client_set_header(h,"Authorization",auth.c_str());
    return h;
}

int request(esp_http_client_handle_t h,const char *path,const char *mimetype=nullptr,const char *body=nullptr,size_t length=0) {
    if (!h) return 0;
    const String url=baseUrl+path;
    esp_http_client_set_url(h,url.c_str());
    esp_http_client_set_method(h,body?HTTP_METHOD_POST:HTTP_METHOD_GET);
    esp_http_client_set_post_field(h,body,(int)length);
    if (mimetype) esp_http_client_set_header(h,"Content-Type",mimetype);
    return esp_http_client_perform(h)==ESP_OK?esp_http_client_get_status_code(h):0;
}

#include "cloud_ota.h"

bool acceptReply(cJSON *root,uint32_t epoch,uint32_t now,uint32_t elapsed) {
    takeOtaOffer(cJSON_GetObjectItemCaseSensitive(root,"ota"));
    Command next{};
    next.stationEpoch=epoch;
    next.wireEpoch=wireEpoch.load();
    const uint32_t mixTTL=field(root,"mix_ms",0,1,1500);
    if(mixTTL>elapsed && elapsed<600 && (uint32_t)field(root,"mix_boot",0,1,INT32_MAX)==bootId) {
        next.mixRev=field(root,"mix_rev",0,1,32767);
        next.mixOn=field(root,"mix_on",-1,0,1);
        next.mixUntil=now+mixTTL-elapsed;
    }
    next.camera=field(root,"camera",0,0,2);
    const uint32_t grant=(uint32_t)field(root,"grant",0,0,INT32_MAX);
    const bool granted=grant && (uint32_t)field(root,"boot_id",0,1,INT32_MAX)==bootId;
    next.left=field(root,"left",0,-RC_MAX_DUTY,RC_MAX_DUTY);
    next.right=field(root,"right",0,-RC_MAX_DUTY,RC_MAX_DUTY);
    next.upper=field(root,"mixer",0,0,1)|field(root,"pump",0,0,1)*2;
    next.jogId=field(root,"jog_id",0,0,INT32_MAX);
    next.mode=field(root,"mode",0,0,RC_TEST_SERVO_ONCE);
    next.value=field(root,"value",0,-1,RC_TEST_SLIDE_MAX_STEPS);
    next.holdMode=field(root,"hold_mode",0,RC_TEST_SERVO,RC_TEST_SLIDE_HOLD_B);
    next.holdValue=field(root,"hold_value",0,-1,RC_TEST_SLIDE_MAX_HZ);
    const auto bench=cJSON_GetObjectItemCaseSensitive(root,"spray");
    if(bench && elapsed<=450u && (uint32_t)field(bench,"boot_id",0,1,INT32_MAX)==bootId) {
        const uint32_t lease=(uint32_t)field(bench,"lease_ms",0,0,3000);
        const uint32_t ttl=(uint32_t)field(bench,"ttl_ms",0,0,1800);
        next.bench.key=(uint32_t)field(bench,"key",0,0,INT32_MAX);
        if(lease>elapsed) next.bench.leaseUntil=now+lease-elapsed;
        const int op=field(bench,"op",-1,0,RC_SPRAY_RESET_SLIDE);
        if(ttl>elapsed && op>=0 && op!=RC_SPRAY_HOLD_SLIDE && op!=RC_SPRAY_HOLD_SERVO) {
            next.bench.id=(uint32_t)field(bench,"id",0,0,INT32_MAX);
            next.bench.op=op;
            next.bench.arg=field(bench,"arg",0,-3600,7200);
            next.bench.commandUntil=now+ttl-elapsed;
        }
    }
    const bool moving=next.left || next.right || next.upper || next.jogId || next.holdMode;
    const unsigned ttl=(unsigned)field(root,"ttl_ms",0,0,moving?250:900);
    next.stale=granted && (elapsed>(moving?maxRtt:450u) || ttl<=elapsed);
    if (granted && !next.stale) {
        next.grant=grant;next.deadline=now+ttl-elapsed;
    }
    controlRtt.store(elapsed);
    if(next.stale) ++lateReplies;
    xQueueOverwrite(incoming,&next);
    return granted && moving;
}

#include "control_socket.h"

void commandTask(void *) {
    uint32_t tryAfter=0;
    String response;
    esp_http_client_handle_t h=nullptr;
    uint32_t clientEpoch=0;
    unsigned reconnectDelay=120;
    for (;;) {
        const uint32_t epoch=stationEpoch.load();
        const bool online=network();
        if(!online || clientEpoch!=epoch) {
            lastPollHttp.store(0);
            if(h) {esp_http_client_cleanup(h);h=nullptr;}
            clientEpoch=epoch;
            reconnectDelay=120;
        }
        if(!online) {
            delay(250);
            continue;
        }
        if(!h) h=client(&response);
        response="";
        const uint32_t start=millis();
        const int status=request(h,"/api/v1/device/command?ws=1");
        if(epoch!=stationEpoch.load()) continue;
        const uint32_t now=millis(), elapsed=now-start;
        cJSON *root=status==200?cJSON_Parse(response.c_str()):nullptr;
        lastPollHttp.store(status==200 && !root?0:status);
        if(!root) {
            // A timed-out TCP/TLS session can keep failing if the handle is reused.
            if(h) {esp_http_client_cleanup(h);h=nullptr;}
            delay(reconnectDelay);
            reconnectDelay=min(reconnectDelay*2u,500u);
            continue;
        }
        reconnectDelay=120;
        const bool upgrade=!localBusy.load() && (!tryAfter || !before(now,tryAfter)) &&
            cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root,"ws")) && !field(root,"grant",0,0,INT32_MAX);
        const bool moving=acceptReply(root,epoch,now,elapsed);
        cJSON_Delete(root);
        if(upgrade && !activeCamera.load()) {
            esp_http_client_cleanup(h); h=nullptr;
            runSocket(epoch);
            tryAfter=millis()+30000;
            continue;
        }
        delay(localBusy.load()?450:(moving?40:80));
    }
}

void pushTask(void *) {
    esp_http_client_handle_t h=nullptr;
    auto *jpeg=(uint8_t*)heap_caps_malloc(maxJpeg,MALLOC_CAP_SPIRAM);
    uint32_t lastReport=0,lastFrame=0,clientEpoch=0,sentSequence[2]={};
    unsigned frameInterval=155;
    const auto resetClient=[&]() {
        if (!h) return;
        esp_http_client_cleanup(h);
        h=nullptr;
        ++uploadResets;
    };
    for (;;) {
        hotspot::tick(millis());
        if(otaPushState.load()!=PUSH_RUNNING) {
            if(h) {esp_http_client_cleanup(h);h=nullptr;}
            unsigned requested=PUSH_YIELD;
            otaPushState.compare_exchange_strong(requested,PUSH_IDLE);
            delay(20);
            continue;
        }
        const uint32_t epoch=stationEpoch.load();
        const bool online=network();
        const uint32_t now=millis();
        if (!online || clientEpoch!=epoch) {
            resetClient();
            lastTelemetryHttp.store(0);
            lastFrameHttp.store(0);
            clientEpoch=epoch;
            lastReport=now-700;
        }
        if (!online) {
            delay(250);
            continue;
        }
        const bool benchTraffic=benchTelemetryFast.load();
        bool reporting=false;
        if (reportUrgent.load() || !fresh(now,lastReport,benchTraffic?140:700)) {
            String body;
            xSemaphoreTake(snapshotLock,portMAX_DELAY);
            body=std::move(snapshot);
            reportUrgent.store(false);
            xSemaphoreGive(snapshotLock);
            if (body.length()) {
                reporting=true;
                if (!h) h=client();
                const int status=request(h,"/api/v1/device/telemetry","application/json",body.c_str(),body.length());
                if(epoch!=stationEpoch.load()) continue;
                lastTelemetryHttp.store(status);
                // A slow HTTPS POST must leave a slot for the next frame.
                lastReport=millis();
                if (!status) resetClient();
            }
        }
        // Give the status upload the first new connection after a transport failure.
        const int port=activeCamera.load();
        // Cap JPEG socket waits and discard superseded frames. Never modify the LAN stream.
        if(localBusy.load()) { delay(30); continue; }
        if (h && !reporting && !reportUrgent.load() && lastTelemetryHttp.load()==204 && jpeg && port && !fresh(now,lastFrame,frameInterval)) {
            uint32_t id=0,age=0;
            const size_t len=brown_vision_copy_with_age(port-1,jpeg,maxJpeg,&id,&age);
            if (len && age<=750u && id!=sentSequence[port-1] && activeCamera.load()==port) {
                lastFrame=now;
                const char *path=port==1?"/api/v1/device/frame/1":"/api/v1/device/frame/2";
                char ageHeader[16];
                snprintf(ageHeader,sizeof ageHeader,"%lu",(unsigned long)age);
                esp_http_client_set_header(h,"X-Source-Age-Ms",ageHeader);
                esp_http_client_set_timeout_ms(h,400);
                const int status=request(h,path,"image/jpeg",(const char*)jpeg,len);
                esp_http_client_set_timeout_ms(h,900);
                const unsigned spent=millis()-now;
                framePostMs.store(spent);
                frameInterval=cloudFrameInterval(frameInterval,spent,controlRtt.load(),status);
                esp_http_client_delete_header(h,"X-Source-Age-Ms");
                if(epoch!=stationEpoch.load()) continue;
                lastFrameHttp.store(status);
                if (status==204) sentSequence[port-1]=id;
                if (!status) resetClient();
            }
        }
        delay(30);
    }
}
}

static bool cloudControlActive() {return cloud::applied.grant!=0;}
static void cloudCancelGrant() {cloud::cancelGrant();}

static void cloudStart() {
    using namespace cloud;
    control_trace_init();
    if(previous_control.magic) Serial.printf("PREVIOUS_CONTROL stage=%lu core=%lu pc=0x%08lx\n",
        (unsigned long)previous_control.stage,(unsigned long)previous_control.cpu,(unsigned long)previous_control.pc);
    readConfig();
    readOtaTrial();
    if (!baseUrl.length()) return;
    incoming=xQueueCreate(1,sizeof(Command));snapshotLock=xSemaphoreCreateMutex();
    otaOffers=xQueueCreate(1,sizeof(OtaJob));
    if (!incoming || !snapshotLock || !otaOffers) {
        if(incoming) vQueueDelete(incoming);
        if(snapshotLock) vSemaphoreDelete(snapshotLock);
        if(otaOffers) vQueueDelete(otaOffers);
        incoming=nullptr;snapshotLock=nullptr;otaOffers=nullptr;return;
    }
    WiFi.mode(WIFI_AP_STA);
    WiFi.setMinSecurity(wifiPassword.isEmpty()?WIFI_AUTH_OPEN:WIFI_AUTH_WPA2_PSK);
    // On association, choose among matching APs across channels by signal strength.
    WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);
    WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);
    WiFi.onEvent(onStationEvent);
    WiFi.setAutoReconnect(true);WiFi.setSleep(false);WiFi.begin(wifiName.c_str(),wifiPassword.c_str());
    configTime(0,0,"ntp.tencent.com","pool.ntp.org");
    do {bootId=esp_random()&0x7fffffffu;} while(!bootId);
    const bool commandsStarted=xTaskCreate(commandTask,"cloud_commands",8192,nullptr,3,nullptr)==pdPASS;
    const bool telemetryStarted=xTaskCreate(pushTask,"cloud_data",8192,nullptr,2,nullptr)==pdPASS;
    // sensorsStart() already initialized the shared vision worker.
    workersReady=commandsStarted && telemetryStarted;
    authorized=workersReady;
    transportHealthyAt=millis();
}

static void cloudTick(uint32_t now) {
    using namespace cloud;
    if(scanPending) {
        const int found=WiFi.scanComplete();
        if(found!=WIFI_SCAN_RUNNING) {
            unsigned matches=0;
            for(int i=0;i<found;++i) if(WiFi.SSID(i)==scanSsid) {
                ++matches;
                Serial.printf("WIFI_SCAN match channel=%ld rssi=%ld auth=%u\n",
                  (long)WiFi.channel(i),(long)WiFi.RSSI(i),(unsigned)WiFi.encryptionType(i));
            }
            Serial.printf("WIFI_SCAN done count=%u result=%d\n",matches,found);
            WiFi.scanDelete();scanPending=false;
            WiFi.setAutoReconnect(true);
            if(baseUrl.length() && WiFi.status()!=WL_CONNECTED) WiFi.reconnect();
        }
    }
    if (!incoming) {
        brown_vision_select(lanPreviewActive() ? (unsigned)lanPreviewCamera()+1u : 0u);
        if(bootTrial) cloudOtaTick(now);
        return;
    }
    const uint32_t epoch=stationEpoch.load();
    const uint32_t wire=wireEpoch.load();
    if (applied.grant && (applied.stationEpoch!=epoch || applied.wireEpoch!=wire ||
                         !before(now,applied.deadline))) stopAll();
    Command next{};
    const bool gotCommand=xQueueReceive(incoming,&next,0)==pdTRUE && next.stationEpoch==epoch && next.wireEpoch==wire;
    benchTick(gotCommand?&next.bench:nullptr,now);
    benchTelemetryFast.store(benchOwned() || (benchReceiptId && fresh(now,benchReceiptAt,2500)));
    const bool localPreview=lanPreviewActive();
    localBusy.store(localPreview || token || (sprayToken && !benchOwned()));
    if(localBusy.load()) activeCamera.store(0);
    if (gotCommand) {
        if(next.mixRev && before(now,next.mixUntil) && authorized && !scanPending &&
           !localBusy.load() && !sprayOwnsControl() && !sprayStopPending &&
           setMixer(next.mixOn,next.mixRev)) reportUrgent.store(true);
        if(mixerRev) next.upper&=RC_UPPER_PUMP;
        cameraAt=now;
        if (!localBusy.load() && !otaLocked && activeCamera.load()!=next.camera) {
            activeCamera.store(next.camera);
            /* Use the proven LAN profile to avoid repeated high-mode fallback. The STM32 keeps
               its existing supported-mode fallback; never upscale pixels. */
            if (next.camera) cameras_select(next.camera-1,CAMERA_QUALITY_LOW);
            else cameras_stop();
        }
        const bool premature=(waitingArm || applied.grant!=next.grant) &&
            (next.left || next.right || next.upper || next.jogId || next.holdMode);
        if (!next.stale && (!authorized || token || localPreview || sprayOwnsControl() || sprayStopPending || premature || otaLocked || scanPending || !mcuLive() || mcuEstop || !next.grant ||
            !before(now,next.deadline) || next.grant==rejectedGrant)) {
            if (applied.grant) stopAll();
            if (next.grant && next.grant!=rejectedGrant) {rejectedGrant=next.grant;controlChanged=true;}
        } else if(!next.stale) {
            if (applied.grant!=next.grant) {
                control_trace.stage=CONTROL_STOP;
                stopAll();
                control_trace.stage=CONTROL_ARM;
                cloudArmSeq=sendFrame(RC_ARM);
                control_trace.stage=CONTROL_WAIT;
                waitingArm=true;armAt=now;
            }
            applied=next;
        }
    }
    if (waitingArm) {
        const auto result=rc_arm_result_at(now,armAt,cloudArmSeq,mcuStatusSeq,mcuArmed);
        if (result==RC_ARM_OK) {
            waitingArm=false;armAckMs=now-armAt;controlChanged=true;
            control_trace.stage=CONTROL_READY;
        } else if(result==RC_ARM_FAILED) {
            ++armTimeouts;stopAll();
        }
    }
    if (!strcmp(jogPhase,"sent") && !testPending && mcuTestSeq==pendingTestSeq)
        jogPhase="confirmed";
    if (applied.grant && (!authorized || token || localPreview || sprayOwnsControl() || sprayStopPending || otaLocked || scanPending || !mcuLive() || mcuEstop ||
        (testBusy() && !testLive()) || (testPending && !fresh(now,testQueuedAt,400)) ||
        !driveWithinLimit(applied.left,applied.right) || !before(now,applied.deadline) ||
        (!waitingArm && !mcuArmed))) stopAll();
    if (activeCamera.load() && (otaLocked || !fresh(now,cameraAt,2500))) {
        activeCamera.store(0);
        if (!token) cameras_stop();
    }
    brown_vision_select(localPreview?(unsigned)lanPreviewCamera()+1u:activeCamera.load());
    if (rc_snapshot_due(now,lastSnapshot,waitingArm || awaitingArm,controlChanged,benchTelemetryFast.load())) {
        lastSnapshot=now;
        if(captureSnapshot(controlChanged)) controlChanged=false;
    }
    cloudOtaTick(now);
    // Retry only the station interface, after both cloud transports have failed
    // continuously. An application HTTP error alone does not warrant a radio reconnect.
    if (!workersReady || lastPollHttp.load()!=0 || lastTelemetryHttp.load()!=0 || localPreview || token || sprayToken ||
        applied.grant || mcuArmed || testBusy() || sprayMaintenanceBlocked() || otaLocked || bootTrial ||
        scanPending || (WiFi.status()==WL_CONNECTED && time(nullptr)<=1700000000)) {
        transportHealthyAt=now;
    } else if (!fresh(now,transportHealthyAt,30000) && (!staRetries || !fresh(now,lastStaRetry,90000))) {
        lastStaRetry=now;
        ++staRetries;
        Serial.printf("CLOUD sta_reconnect=%lu started=%u\n",(unsigned long)staRetries,(unsigned)WiFi.reconnect());
    }
}

static bool cloudRelay() {
    using namespace cloud;
    if (!applied.grant) return false;
    // STM32 starts at zero on ARM. Its own 300 ms lease outlasts our 200 ms ACK limit.
    if (waitingArm) return true;
    control_trace.stage=CONTROL_RELAY;
    const bool busy=testBusy();
    const bool servoHold=applied.holdMode==RC_TEST_SERVO && (mcuTestFlags&RC_TEST_SERVO_READY) &&
                         (applied.holdValue==-1 || applied.holdValue==1);
    const bool slideHold=(applied.holdMode==RC_TEST_SLIDE_HOLD_A || applied.holdMode==RC_TEST_SLIDE_HOLD_B) &&
                         (mcuTestFlags&RC_TEST_SLIDE_HOLD_READY) &&
                         applied.holdValue>=RC_TEST_SLIDE_MIN_HZ && applied.holdValue<=RC_TEST_SLIDE_MAX_HZ;
    const bool hold=(servoHold || slideHold) && !applied.left && !applied.right && !applied.upper;
    if(actuatorHoldMode && (!hold || actuatorHoldMode!=applied.holdMode ||
       (servoHold && actuatorHoldValue!=applied.holdValue))) {
        sendFrame(RC_ACTUATOR,RC_TEST_IDLE,0);
        actuatorHoldMode=0;actuatorHoldValue=0;testPending=false;
    }
    sendFrame(RC_DRIVE,busy||hold?0:applied.left,busy||hold?0:applied.right);
    sendFrame(RC_UPPER,busy||hold?0:applied.upper);
    if(hold && !testPending && testLive() && upperLive() && !mcuLeft && !mcuRight && !mcuUpperMask &&
       (!mcuTestMode || mcuTestMode==applied.holdMode)) {
        const uint16_t seq=sendFrame(RC_ACTUATOR,applied.holdMode,applied.holdValue);
        if(!actuatorHoldMode) {
            pendingTestSeq=seq;testPending=true;testQueuedAt=millis();++actuatorForwards;
        }
        actuatorHoldMode=(uint8_t)applied.holdMode;actuatorHoldValue=applied.holdValue;
    }
    const bool slide=(applied.mode==RC_TEST_SLIDE_A || applied.mode==RC_TEST_SLIDE_B);
    const bool servo=applied.mode==RC_TEST_SERVO_ONCE;
    const bool valid=(slide && applied.value>=1 && applied.value<=RC_TEST_SLIDE_MAX_STEPS &&
                      (mcuTestFlags&RC_TEST_SLIDE_READY)) ||
                     (servo && (applied.value==-1 || applied.value==1) &&
                      (mcuTestFlags&RC_TEST_SERVO_READY));
    if (applied.jogId && applied.jogId!=lastJog) {
        lastJog=applied.jogId;
        if (valid && !busy && testLive() && upperLive() && !mcuLeft && !mcuRight && !mcuUpperMask &&
            !applied.left && !applied.right && !applied.upper) {
            pendingTestSeq=sendFrame(RC_ACTUATOR,applied.mode,applied.value);
            testPending=true;testQueuedAt=millis();++actuatorForwards;jogPhase="sent";
        } else jogPhase="rejected";
    }
    return true;
}

static void cloudDiagnostic() {
    if (!cloud::baseUrl.length()) return;
    const bool connected=WiFi.status()==WL_CONNECTED;
    Serial.printf("CLOUD wifi=%u ip=%s ntp=%u http=%d remote=%u bssid=%s channel=%d rssi=%d post=%d video=%d epoch=%lu wifi_reason=%u upload_resets=%lu sta_retries=%lu ota=%lu/%lu/%u/%u\n",
      (unsigned)connected,connected?WiFi.localIP().toString().c_str():"-",
      (unsigned)(time(nullptr)>1700000000),connected?cloud::lastPollHttp.load():0,
      (unsigned)cloud::authorized,connected?WiFi.BSSIDstr().c_str():"-",connected?(int)WiFi.channel():0,
      connected?(int)WiFi.RSSI():0,cloud::lastTelemetryHttp.load(),cloud::lastFrameHttp.load(),
      (unsigned long)cloud::stationEpoch.load(),cloud::lastDisconnectReason.load(),
      (unsigned long)cloud::uploadResets.load(),(unsigned long)cloud::staRetries,(unsigned long)cloud::otaOffered,(unsigned long)cloud::otaTaken,cloud::otaGate,(unsigned)cloud::bootTrial);
}

static bool cloudOtaTrial() {return cloud::bootTrial;}
