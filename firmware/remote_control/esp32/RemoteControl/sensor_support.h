#pragma once
/* Reuses the original Arduino control/OTA loop. Camera I/O runs in separate
 * IDF tasks; no image is sent through the motor UART. */
struct RangeSample {int16_t mm=-1,status=259;uint16_t seq=0;uint32_t at=0;bool seen=false;};
static RangeSample ranges[3];
#ifdef TREE_CAMERA_SPI
static uint16_t cameraAttempts=0,cameraAcks=0,cameraBits=0;
static uint32_t cameraDiagAt=0;
static bool cameraDiagSeen=false;
#endif
#ifdef TREE_SENSOR_USB
#pragma push_macro("HTTP_ANY")
#undef HTTP_ANY
#include "cameras.h"
#ifdef TREE_CAMERA_STM32_HUB
#include "brown_vision.h"
#endif
#include <esp_http_server.h>
#pragma pop_macro("HTTP_ANY")
#include <lwip/sockets.h>
#include "src/rc_camera_access.h"
#include "control_recovery.h"
extern const unsigned char sensor_page_start[] asm("_binary_index_html_start");
extern const unsigned char sensor_page_end[] asm("_binary_index_html_end");
static bool sensorsStarted=false;
static constexpr uint32_t LAN_PREVIEW_LEASE_MS=4500u;
static portMUX_TYPE lanPreviewMux=portMUX_INITIALIZER_UNLOCKED;
struct LanPreviewLease {
 uint32_t key=0, refreshed=0;
 int camera=-1;
};
static LanPreviewLease lanPreview;

static bool lanPreviewActive() {
 const uint32_t now=millis();
 portENTER_CRITICAL(&lanPreviewMux);
 const bool active=lanPreview.key && rc_preview_fresh(now,lanPreview.refreshed,LAN_PREVIEW_LEASE_MS);
 portEXIT_CRITICAL(&lanPreviewMux);
 return active;
}

#ifdef TREE_CAMERA_STM32_HUB
static unsigned lanVisionPort() {
 // Only the work camera needs local vision. The front stream stays raw.
 return lanPreviewActive() && lanPreview.camera==1 ? 2u : 0u;
}
#endif
static bool renewLanPreview(uint32_t key,int camera) {
 const uint32_t now=millis();
 portENTER_CRITICAL(&lanPreviewMux);
 const bool active=key && lanPreview.key==key && lanPreview.camera==camera &&
                   rc_preview_fresh(now,lanPreview.refreshed,LAN_PREVIEW_LEASE_MS);
 if(active && now-lanPreview.refreshed<LAN_PREVIEW_LEASE_MS) lanPreview.refreshed=now;
 portEXIT_CRITICAL(&lanPreviewMux);
 return active;
}

static void resetLanPreview() {
 portENTER_CRITICAL(&lanPreviewMux);
 lanPreview={};
 portEXIT_CRITICAL(&lanPreviewMux);
}

// The image server can renew the current lease from its own task, but only
// the control loop can change which camera the lease owns.
static uint32_t lanPreviewKey() {
 portENTER_CRITICAL(&lanPreviewMux);
 const uint32_t key=lanPreview.key;
 portEXIT_CRITICAL(&lanPreviewMux);
 return key;
}
#endif
static void sensorPreviewTick() {
#ifdef TREE_SENSOR_USB
 const uint32_t now=millis();
 portENTER_CRITICAL(&lanPreviewMux);
 const bool expired=lanPreview.key && !rc_preview_fresh(now,lanPreview.refreshed,LAN_PREVIEW_LEASE_MS);
 if(expired) lanPreview={};
 portEXIT_CRITICAL(&lanPreviewMux);
 if(expired) (void)cameras_stop();
#endif
}
static void sensorReceive(const rc_frame_t &f) {
#ifdef TREE_CAMERA_SPI
 if(f.type==RC_STATUS_CAMERA) {
  cameraAttempts=f.seq;cameraAcks=(uint16_t)f.left;cameraBits=(uint16_t)f.right;
  cameraDiagAt=millis();cameraDiagSeen=true;return;
 }
#endif
 if(f.type<0x90 || f.type>0x92) return;
 RangeSample &s=ranges[f.type-0x90];
 if(!s.seen || s.seq!=f.seq) s.at=millis();
 s.mm=f.left;s.status=f.right;s.seq=f.seq;s.seen=true;
}
static String sensorRangeJSON() {
 String json="[";uint32_t now=millis();
 for(unsigned i=0;i<3;i++) {
  const RangeSample &s=ranges[i];
  bool valid=s.seen && now-s.at<750u && s.status==0 &&
             s.mm>=RC_TOF_MIN_MM && s.mm<=RC_TOF_MAX_REPORTED_MM;
  if(i) json+=",";
  json+="{\"id\":"+String(i)+",\"valid\":"+(valid?"true":"false")+",\"mm\":"+(valid?String(s.mm):String("null"))+
   ",\"status\":"+String(s.status)+",\"status_text\":\""+
   String(s.status==0?"valid":s.status==7?"maximum convergence time":s.status==260?"below configured 20 mm minimum":
          s.status==256?"I2C communication failed":s.status==257?"sensor timeout":s.status==258?"unexpected model ID":
          s.status==259?"no sample yet":"sensor range error")+
   "\",\"seq\":"+String(s.seq)+",\"age_ms\":"+(s.seen?String(now-s.at):String("null"))+"}";
 }
 return json+"]";
}
static void sensorBeginMaintenance() {
#ifdef TREE_SENSOR_USB
 resetLanPreview();
 if(sensorsStarted) (void)cameras_stop();
#endif
}
static bool sensorMaintenanceReady() {
#ifdef TREE_SENSOR_USB
 return !sensorsStarted || cameras_idle();
#else
 return true;
#endif
}
static void sensorRoutes() {
#ifdef TREE_SENSOR_USB
 server.on("/api/usb/status",HTTP_GET,[](){
  cJSON *o=usb_diagnostics_json();char *text=cJSON_PrintUnformatted(o);
  reply(text?200:500,text?String(text):String("{}"));free(text);cJSON_Delete(o);
 });
#endif
 server.on("/api/sensors/status",HTTP_GET,[](){
  String json=String("{\"firmware\":\"")+FW_VERSION+"\",\"stm32_online\":"+(mcuLive()?"true":"false")+
#if defined(TREE_CAMERA_STM32_HUB)
   ",\"motor_control_enabled\":true,\"camera_mode\":\"stm32_usb_hub\",\"tof\":"+sensorRangeJSON()+",\"cameras\":";
#elif defined(TREE_CAMERA_SPI)
   ",\"motor_control_enabled\":true,\"camera_mode\":\"usb_and_stm32_spi\",\"tof\":"+sensorRangeJSON()+",\"cameras\":";
#else
   ",\"motor_control_enabled\":true,\"camera_mode\":\"one_stream_at_a_time\",\"tof\":"+sensorRangeJSON()+",\"cameras\":";
#endif
#ifdef TREE_SENSOR_USB
  cJSON *c=cameras_json();char *text=cJSON_PrintUnformatted(c);
  json+=text?text:"[]";free(text);cJSON_Delete(c);
#ifdef TREE_CAMERA_STM32_HUB
  brown_vision_stats_t v{};brown_vision_stats(&v);
  const uint32_t now=(uint32_t)(esp_timer_get_time()/1000);
  const bool valid=lanVisionPort()==2 && v.camera==2 && rc_visual_center_fresh(&v.center,now);
  json+=",\"visual_center\":{\"observation_only\":true,\"fresh\":"+String(valid?"true":"false")+
   ",\"centered\":"+(valid && rc_visual_centered(&v.center,now)?"true":"false")+
   ",\"true_center_known\":"+(valid && v.center.exact?"true":"false")+
   ",\"sample_age_ms\":"+(valid?String(now-v.center.at_ms):String("null"))+
   ",\"horizontal_error_permille\":"+(valid && v.center.exact?String(v.center.error_permille):String("null"))+
   ",\"streak\":"+String(valid?v.center.streak:0)+",\"processed\":"+String(v.processed)+"}";
#endif
#else
  json+="[]";
#endif
  json+=",\"usb\":";
#ifdef TREE_SENSOR_USB
  cJSON *u=usb_diagnostics_json();char *usbText=cJSON_PrintUnformatted(u);
  json+=usbText?usbText:"{}";free(usbText);cJSON_Delete(u);
#else
  json+="null";
#endif
#ifdef TREE_CAMERA_SPI
  if(cameraDiagSeen && millis()-cameraDiagAt<1000u) {
   json+=",\"stm32_camera_diag\":{\"spi_init\":";json+=(cameraBits&1)?"true":"false";
   json+=",\"ready_in\":";json+=(cameraBits&2)?"true":"false";
   json+=",\"usb_host_init\":";json+=(cameraBits&4)?"true":"false";
   json+=",\"usb_attached\":";json+=(cameraBits&8)?"true":"false";
   json+=",\"usb_state\":"+String((cameraBits>>4)&15)+",\"spi_attempts\":"+String(cameraAttempts)+
    ",\"spi_acks\":"+String(cameraAcks)+"}";
  }
#endif
  reply(200,json+"}");
 });
#ifdef TREE_SENSOR_USB
 server.on("/sensors",HTTP_GET,[](){server.sendHeader("Cache-Control","no-store");server.send_P(200,"text/html; charset=utf-8",(const char*)sensor_page_start,sensor_page_end-sensor_page_start-1);});
 server.on("/api/camera/select",HTTP_POST,[](){
  if(otaLocked) {reply(423,"{\"error\":\"firmware maintenance lock\"}");return;}
  const bool homepage=server.arg("preview")=="1";
  if(!homepage && lanPreviewActive()) {
   reply(409,"{\"error\":\"局域网首页正在预览，请先停止预览\"}");return;
  }
#ifdef TREE_CAMERA_STM32_HUB
  if(homepage && (cloudControlActive() || (server.arg("check")=="1" && (token || mcuArmed || !mcuLive() || mcuEstop)))) {
   reply(409,"{\"error\":\"云端正在操控，请先退出云端遥控\"}");return;
  }
#endif
  long id,format;
  if(!numberArg("id",0,1,id)||!numberArg("format",0,23,format)) {reply(400,"{\"error\":\"invalid camera or format\"}");return;}
  uint32_t key=0;
  if(homepage) {
   long requested=0;
   if(server.hasArg("lease") && !numberArg("lease",1,0x7fffffffL,requested)) {
    reply(400,"{\"error\":\"预览会话无效\"}");return;
   }
   key=lanPreviewKey();
   if(key && key!=(uint32_t)requested) {
    reply(409,"{\"error\":\"另一页面正在预览，请先停止该页面的预览\"}");return;
   }
  }
  esp_err_t e=cameras_select((int)id,(int)format);
  if(homepage && e==ESP_OK) {
   if(!key) key=1u+esp_random()%0x7fffffffu;
   const uint32_t now=millis();
   portENTER_CRITICAL(&lanPreviewMux);
   lanPreview={key,now,(int)id};
   portEXIT_CRITICAL(&lanPreviewMux);
   reply(202,String("{\"result\":\"ESP_OK\",\"lease\":")+String(key)+"}");
   return;
  }
  reply(e==ESP_OK?202:400,String("{\"result\":\"")+esp_err_to_name(e)+"\"}");
 });
 server.on("/api/camera/stop",HTTP_POST,[](){
  const bool homepage=server.arg("preview")=="1";
  if(!homepage && lanPreviewActive()) {
   reply(409,"{\"error\":\"局域网首页正在预览，请先停止预览\"}");return;
  }
  if(homepage) {
   long requested;
   if(!numberArg("lease",1,0x7fffffffL,requested)) {
    reply(400,"{\"error\":\"预览会话无效\"}");return;
   }
   if(lanPreviewKey()!=(uint32_t)requested) {
    reply(202,"{\"result\":\"stopped\"}");return;
   }
   resetLanPreview();
  }
  esp_err_t e=cameras_stop();reply(e==ESP_OK?202:503,String("{\"result\":\"")+esp_err_to_name(e)+"\"}");
 });
#endif
}
#ifdef TREE_CAMERA_STM32_HUB
static void cameraSerialDiagnostic() {
  static char line[600];
  static unsigned length=0;
  static bool overflow=false;
  for(unsigned budget=96;budget && Serial.available();--budget) {
    const int ch=Serial.read();
    if(ch=='\r') continue;
    if(ch!='\n') {
      if(length+1<sizeof line) line[length++]=(char)ch;
      else overflow=true;
      continue;
    }
    line[length]='\0';
    if(overflow) Serial.println("Serial command too long");
    else if(cloud::console(line)) {}
    else if(!otaLocked && length==7 && !memcmp(line,"cam ",4) && line[5]==' ' &&
       line[4]>='1' && line[4]<='2' && line[6]>='0' && line[6]<='2') {
      const esp_err_t result=cameras_select(line[4]-'1',line[6]-'0');
      Serial.printf("CAMERA start %c/%c %s\n",line[4],line[6],esp_err_to_name(result));
    } else if(length==4 && !memcmp(line,"cam0",4)) {
      const esp_err_t result=cameras_stop();
      Serial.printf("CAMERA stop %s\n",esp_err_to_name(result));
    }
    length=0;overflow=false;
  }
}
#endif
static void sensorsStart() {
#ifdef TREE_SENSOR_USB
 cameras_init();sensorsStarted=true;
 httpd_config_t c=HTTPD_DEFAULT_CONFIG();c.server_port=81;c.ctrl_port=32769;c.stack_size=6144;
 c.lru_purge_enable=true;c.send_wait_timeout=2;c.recv_wait_timeout=2;
 httpd_handle_t h=nullptr;ESP_ERROR_CHECK(httpd_start(&h,&c));
 httpd_uri_t image={};image.uri="/camera.jpg";image.method=HTTP_GET;
 image.handler=[](httpd_req_t *r)->esp_err_t {
  sockaddr_storage addr={};socklen_t size=sizeof addr;
  httpd_resp_set_hdr(r,"Access-Control-Allow-Origin","*");
  bool local=false;
  if(getsockname(httpd_req_to_sockfd(r),reinterpret_cast<sockaddr*>(&addr),&size)==0) {
    if(addr.ss_family==AF_INET && size>=sizeof(sockaddr_in)) {
      const auto *v4=reinterpret_cast<const sockaddr_in*>(&addr);
      local=rc_camera_ap_address(reinterpret_cast<const uint8_t*>(&v4->sin_addr),4);
    }
#if CONFIG_LWIP_IPV6
    else if(addr.ss_family==AF_INET6 && size>=sizeof(sockaddr_in6)) {
      const auto *v6=reinterpret_cast<const sockaddr_in6*>(&addr);
      local=rc_camera_ap_address(reinterpret_cast<const uint8_t*>(&v6->sin6_addr),16);
    }
#endif
  }
  if(!local) {
    httpd_resp_set_status(r,"403 Forbidden");return httpd_resp_sendstr(r,"camera on local AP only");
  }
  httpd_resp_set_hdr(r,"X-Camera-Access",addr.ss_family==AF_INET?"ap-v4":"ap-v4-mapped");
  char query[64],id[8],lease[12];
  if(httpd_req_get_url_query_str(r,query,sizeof(query))!=ESP_OK || httpd_query_key_value(query,"id",id,sizeof(id))!=ESP_OK ||
     (strcmp(id,"0") && strcmp(id,"1"))) return httpd_resp_send_err(r,HTTPD_400_BAD_REQUEST,"invalid camera id");
  if(httpd_query_key_value(query,"lease",lease,sizeof lease)==ESP_OK) {
    char *end=nullptr;
    const unsigned long key=strtoul(lease,&end,10);
    if(strspn(lease,"0123456789")!=strlen(lease) || !key || key>0x7fffffffu || *end ||
       !renewLanPreview((uint32_t)key,id[0]-'0')) {
      httpd_resp_set_hdr(r,"Access-Control-Allow-Origin","*");
      httpd_resp_set_hdr(r,"Cache-Control","no-store");
      httpd_resp_set_status(r,"409 Conflict");
      return httpd_resp_sendstr(r,"preview expired");
    }
  }
  return cameras_jpeg(r,id[0]-'0');
 };
 ESP_ERROR_CHECK(httpd_register_uri_handler(h,&image));
#endif
}
