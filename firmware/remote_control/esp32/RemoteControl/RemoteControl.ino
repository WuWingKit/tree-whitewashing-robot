/* Adapted from local esp32s3_wifi.ino's WiFi/Serial setup.
 * Adds SoftAP, browser controls, leased commands and a CRC-protected UART.
 * Select ESP32S3 Dev Module; use the board's USB-UART connector to upload. */
#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <esp_system.h>
#include <errno.h>
#include "src/rc_protocol.h"
#ifdef TREE_CAMERA_STM32_HUB
#include "stm32_ota.h"
#endif
#include "web_ui.h"
#include "bench_ui.h"
#include "robot_pinmap.h"

static const char *AP_SSID="TreeRobotTest";
static const char *AP_PASS="TreeTest2026"; // Demo-only AP; change before shared use.
static const uint32_t PC_LEASE_MS=250, PC_IDLE_LEASE_MS=1500, MCU_LEASE_MS=350;
class ControlWebServer : public WebServer {
public:
  ControlWebServer() : WebServer(IPAddress(192,168,4,1),80) {}

  void handleClient() {
    // Browser preconnections can occupy the single request slot without sending data.
    if(_currentStatus==HC_WAIT_READ && !_currentClient.available()) {
      const uint32_t waiting=millis()-_statusChange;
      if(waiting>=100u || (waiting>=20u && _server.hasClient())) {
        _currentClient.stop();
        ++emptyConnectionsDropped;
      }
    }
    WebServer::handleClient();
  }

  uint32_t emptyConnectionsDropped=0;
};
static ControlWebServer server;
static HardwareSerial stm(1);
static rc_parser_t parser={};
static uint16_t txSeq=0,armSeq=0,mcuStatusSeq=0;
static uint32_t token=0,lastPC=0,lastMCU=0,lastRelay=0,lastWebSeq=0,armedAt=0;
static bool seenMCU=false,mcuArmed=false,mcuEstop=false,awaitingArm=false;
static int16_t leftDuty=0,rightDuty=0,mcuLeft=0,mcuRight=0;
static uint32_t uartBytes=0,uartFrames=0;
static int mcuDriveLimit=0;
static uint32_t lastDriveLimit=0;
static uint8_t upperMask=0,mcuUpperMask=0;
static uint8_t mcuUpperLatch=0,mcuUpperPins=0;
static uint32_t lastUpperGPIO=0;
static bool seenUpperGPIO=false;
static uint16_t mixerRev=0;
static uint32_t lastUpperMCU=0;
static uint16_t mcuUpperSeq=0;
static bool seenUpper=false;
static uint32_t lastTestMCU=0,testQueuedAt=0;
static uint16_t mcuTestFlags=0,mcuTestSeq=0,pendingTestSeq=0;
static uint8_t mcuTestMode=0;
static uint16_t mcuServoTxCount=0,mcuServoTarget=0;
static uint32_t lastServoReport=0;
static bool seenServoReport=false;
static bool seenTest=false,testPending=false;
static uint32_t actuatorRequests=0,actuatorForwards=0;
static int16_t wheelSpeed[4]={};
static uint32_t wheelSpeedAt[2]={},wheelModeAt=0;
static uint8_t wheelMode=0,wheelFault=0;
static uint16_t wheelResetAck=0;
static bool wheelModeSeen=false;
static const char *lastControlStop="none";
static void receiveSTM();
#ifdef TREE_CAMERA_STM32_HUB
static uint32_t mcuIapAt=0;
static uint8_t mcuIapSlot=0;
static uint16_t mcuIapGeneration=0;
static bool mcuIapConfirmed=false;
static rc_frame_t iapReply={};
static uint32_t iapReplyCount=0;
static bool stm32IapLive() {
  return mcuIapSlot && (uint32_t)(millis()-mcuIapAt)<MCU_LEASE_MS;
}
static bool cloudControlActive();
static void cloudCancelGrant();
namespace cloud {bool console(const char *line);}
#endif

static void writeFrame(const rc_frame_t &frame) {
  uint8_t bytes[RC_FRAME_SIZE];
  rc_encode(bytes,&frame);stm.write(bytes,sizeof(bytes));
}
static uint16_t sendFrame(uint8_t type,int16_t l=0,int16_t r=0) {
  writeFrame(rc_frame_t{type,++txSeq,l,r});
  return txSeq;
}
static void sprayCancelLease();
static bool sprayMaintenanceBlocked();
static void stopAll() {
  sprayCancelLease();
#ifdef TREE_CAMERA_STM32_HUB
  cloudCancelGrant();
#endif
  token=0;awaitingArm=false;leftDuty=rightDuty=0;upperMask=0;testPending=false;sendFrame(RC_STOP);
}
static bool mcuLive() {return seenMCU && (uint32_t)(millis()-lastMCU)<MCU_LEASE_MS;}
static int driveLimit() {
  if(mcuLive() && mcuDriveLimit && (uint32_t)(millis()-lastDriveLimit)<MCU_LEASE_MS)
    return mcuDriveLimit;
  return RC_LEGACY_MAX_DUTY;
}
static bool driveWithinLimit(int left,int right) {
  const int limit=driveLimit();
  return abs(left)<=limit && abs(right)<=limit;
}
static void reply(int code,const String &body) {
  server.sendHeader("Cache-Control","no-store");server.send(code,"application/json",body);
}
static bool numberArg(const char *key,long min,long max,long &out) {
  if(!server.hasArg(key)) return false;
  String s=server.arg(key);if(!s.length() || s.length()>10) return false;
  char *end=nullptr;errno=0;out=strtol(s.c_str(),&end,10);
  return errno!=ERANGE && end!=s.c_str() && *end=='\0' && out>=min && out<=max;
}
static void sensorBeginMaintenance();
static bool sensorMaintenanceReady();
static bool upperMaintenanceReady();
static void replyControlAck(int code, const char *actuatorError=nullptr);
static bool webLeaseExpired(uint32_t now, bool motionRequested);
#include "ota_support.h"
static bool sprayOwnsControl();
static bool testBusy();
#include "sensor_support.h"
#include "upper_support.h"
static String wheelStatusJSON();
#include "spray_support.h"
static bool webLeaseExpired(uint32_t now, bool motionRequested) {
  // Only a verified neutral interval can use the longer lease. A new
  // movement request always requires a recent heartbeat.
  const bool moving=motionRequested || awaitingArm || leftDuty || rightDuty || upperMask ||
                    mcuLeft || mcuRight || mcuUpperMask || testMotionActive();
  return (uint32_t)(now-lastPC)>=(moving?PC_LEASE_MS:PC_IDLE_LEASE_MS);
}
static void handleArm() {
  if(sprayOwnsControl()) {reply(409,"{\"error\":\"喷涂台架已锁定底盘操控\"}");return;}
  if(otaLocked) {reply(423,"{\"error\":\"firmware maintenance lock\"}");return;}
#ifdef TREE_CAMERA_STM32_HUB
  if(cloudControlActive()) {reply(409,"{\"error\":\"云端正在操控，请先在云端停止并锁定。\"}");return;}
#endif
  uint32_t now=millis();
  if(token && !webLeaseExpired(now,false)) {reply(409,"{\"error\":\"controller busy\"}");return;}
  stopAll();
  if(!mcuLive() || mcuEstop) {reply(503,"{\"error\":\"STM32 offline or stop pressed\"}");return;}
  do {token=esp_random()&0x7fffffffu;} while(!token);
  lastPC=now;armedAt=now;lastWebSeq=0;awaitingArm=true;
  armSeq=sendFrame(RC_ARM);reply(200,"{\"token\":"+String(token)+"}");
}
static void handleDrive() {
  if(server.hasArg("mode")) {handleActuatorTest();return;}
  if(otaLocked) {reply(423,"{\"error\":\"firmware maintenance lock\"}");return;}
  long t,s,l,r;
  if(!numberArg("token",1,2147483647L,t) || !numberArg("seq",1,2147483647L,s) ||
     !numberArg("left",-RC_MAX_DUTY,RC_MAX_DUTY,l) || !numberArg("right",-RC_MAX_DUTY,RC_MAX_DUTY,r) ||
     !driveWithinLimit(l,r)) {
    reply(400,"{\"error\":\"invalid command\"}");return;
  }
  uint8_t requestedUpper=0;
  if(!readUpperRequest(requestedUpper)) return;
  uint32_t now=millis();
  if(!token || (uint32_t)t!=token || (uint32_t)s<=lastWebSeq) {
    reply(409,"{\"error\":\"expired session or old sequence\"}");return;
  }
  if(webLeaseExpired(now,l||r||requestedUpper) || !mcuLive() || mcuEstop ||
     (!mcuArmed && !awaitingArm) || (awaitingArm && (l||r||requestedUpper))) {
    stopAll();reply(409,"{\"error\":\"not armed; release controls and arm again\"}");return;
  }
  if(requestedUpper && !upperLive()) {stopAll();reply(503,"{\"error\":\"upper-control STM32 firmware offline or incompatible\"}");return;}
  if((l || r || requestedUpper) && testBusy()) {reply(409,"{\"error\":\"actuator test in progress\"}");return;}
  lastPC=now;lastWebSeq=(uint32_t)s;leftDuty=(int16_t)l;rightDuty=(int16_t)r;
  upperMask=requestedUpper;
  sendFrame(RC_DRIVE,leftDuty,rightDuty);
  sendUpper();
  replyControlAck(200);
}
static String wheelStatusJSON() {
  const uint32_t now=millis();
  const bool reported=mcuLive() && wheelModeSeen && (uint32_t)(now-wheelModeAt)<600u;
  const uint8_t mode=reported?wheelMode:0;
  String body=String("{\"reported\":")+(reported?"true":"false")+",\"mode\":"+String(mode)+",\"fault_mask\":"+String(mode?wheelFault:0)+",\"cps\":[";
  for(unsigned i=0;i<4;++i) {
    if(i) body+=",";
    if(mode && (uint32_t)(now-wheelSpeedAt[i/2u])<500u) body+=String(wheelSpeed[i]);
    else body+="null";
  }
  return body+"],\"reset_seq\":"+String(wheelResetAck)+"}";
}
static String controlStatusJSON() {
  return String("{\"online\":")+(mcuLive()?"true":"false")+
    ",\"armed\":"+(mcuArmed && !awaitingArm?"true":"false")+",\"estop\":"+(mcuEstop?"true":"false")+
    ",\"owner\":"+(token?"true":"false")+",\"left\":"+String(mcuLeft)+
    ",\"right\":"+String(mcuRight)+",\"drive_max_duty\":"+String(driveLimit())+",\"version\":\""+FW_VERSION+
    "\",\"maintenance\":"+(otaLocked?"true":"false")+",\"uart_bytes\":"+String(uartBytes)+
    ",\"uart_frames\":"+String(uartFrames)+",\"upper\":"+upperJSON()+",\"actuator_test\":"+testJSON()+",\"tof\":"+sensorRangeJSON()+",\"encoders\":"+wheelStatusJSON()+"}";
}
static void replyControlAck(int code, const char *actuatorError) {
  // HTTP acknowledgement covers forwarding only. Status reflects the latest STM32 report.
  String body=actuatorError?String("{\"accepted\":false,\"actuator_error\":\"")+actuatorError+"\"":"{\"accepted\":true";
  if(server.arg("status")=="1" || actuatorError) body+=",\"status\":"+controlStatusJSON();
  reply(code,body+"}");
}
#ifdef TREE_CAMERA_STM32_HUB
#include "cloud_support.h"
#include "tree_align_preview.h"
#endif
void setup() {
  Serial.begin(115200);
  stm.begin(115200,SERIAL_8N1,ROBOT_ESP_UART_RX,ROBOT_ESP_UART_TX);
  sendFrame(RC_STOP);
  WiFi.mode(WIFI_AP);
  if(!WiFi.softAP(AP_SSID,AP_PASS,1,false,2)) {while(true) {sendFrame(RC_STOP);delay(100);}}
  server.on("/",HTTP_GET,[](){server.sendHeader("Cache-Control","no-store");server.sendHeader("Content-Encoding","gzip");server.send_P(200,"text/html; charset=utf-8",(const char*)WEB_UI,sizeof(WEB_UI));});
  server.on("/camera-preview.js",HTTP_GET,[](){
    server.sendHeader("Cache-Control","no-store");
    server.sendHeader("Content-Encoding","gzip");server.send_P(200,"text/javascript; charset=utf-8",(const char*)CAMERA_PREVIEW_JS,sizeof(CAMERA_PREVIEW_JS));
  });
  server.on("/spray-bench/",HTTP_GET,[](){
    server.sendHeader("Cache-Control","no-store");server.sendHeader("Content-Encoding","gzip");
    server.send_P(200,"text/html; charset=utf-8",(const char *)BENCH_HTML,sizeof BENCH_HTML);
  });
  server.on("/spray-bench/field.html",HTTP_GET,[](){
    server.sendHeader("Cache-Control","no-store");server.sendHeader("Content-Encoding","gzip");
    server.send_P(200,"text/html; charset=utf-8",(const char *)FIELD_HTML,sizeof FIELD_HTML);
  });
  server.on("/spray-bench/field.css",HTTP_GET,[](){
    server.sendHeader("Cache-Control","no-store");server.sendHeader("Content-Encoding","gzip");
    server.send_P(200,"text/css; charset=utf-8",(const char *)FIELD_CSS,sizeof FIELD_CSS);
  });
  server.on("/spray-bench/field.js",HTTP_GET,[](){
    server.sendHeader("Cache-Control","no-store");server.sendHeader("Content-Encoding","gzip");
    server.send_P(200,"text/javascript; charset=utf-8",(const char *)FIELD_JS,sizeof FIELD_JS);
  });
  server.on("/spray-bench/limits.html",HTTP_GET,[](){
    server.sendHeader("Cache-Control","no-store");server.sendHeader("Content-Encoding","gzip");
    server.send_P(200,"text/html; charset=utf-8",(const char *)LIMITS_HTML,sizeof LIMITS_HTML);
  });
  server.on("/spray-bench/limits.js",HTTP_GET,[](){
    server.sendHeader("Cache-Control","no-store");server.sendHeader("Content-Encoding","gzip");
    server.send_P(200,"text/javascript; charset=utf-8",(const char *)LIMITS_JS,sizeof LIMITS_JS);
  });
  auto wheelAsset=[](){
    server.sendHeader("Content-Encoding","gzip");
    server.sendHeader("Cache-Control","no-store");
    server.send_P(200,"text/javascript; charset=utf-8",(const char *)WHEEL_STATUS_JS,sizeof WHEEL_STATUS_JS);
  };
  server.on("/wheel_status.js",HTTP_GET,wheelAsset);
  server.on("/spray-bench/wheel_status.js",HTTP_GET,wheelAsset);
  server.on("/spray-bench/bench.js",HTTP_GET,[](){
    server.sendHeader("Cache-Control","no-store");server.sendHeader("Content-Encoding","gzip");
    server.send_P(200,"text/javascript; charset=utf-8",(const char *)BENCH_JS,sizeof BENCH_JS);
  });
  server.on("/spray-bench/bench.css",HTTP_GET,[](){
    server.sendHeader("Content-Encoding","gzip");
    server.sendHeader("Cache-Control","no-store");
    server.send_P(200,"text/css; charset=utf-8",(const char *)BENCH_CSS,sizeof BENCH_CSS);
  });
  server.on("/api/demo/go",HTTP_POST,demoGoRequest);
  server.on("/api/wheel/reset",HTTP_POST,[](){
    if(server.header("X-Tree-Bench")!="1"){reply(403,"{}");return;}
    if(!mcuLive() || !wheelModeSeen || millis()-wheelModeAt>=600u || otaLocked || mcuEstop ||
       token || mcuArmed || mcuLeft || mcuRight || mcuUpperMask || testBusy() ||
       sprayToken || sprayMaintenanceBlocked()
#ifdef TREE_CAMERA_STM32_HUB
       || cloudControlActive()
#endif
      ){reply(409,"{}");return;}
    if((uint16_t)(txSeq+1u)==0)++txSeq;
    const uint16_t seq=sendFrame(RC_WHEEL_RESET);
    reply(202,String("{\"seq\":")+String(seq)+"}");
  });
  server.on("/api/arm",HTTP_POST,handleArm);
  server.on("/api/drive",HTTP_POST,handleDrive);
  server.on("/api/mixer",HTTP_POST,[](){
    long on,rev;
    if(server.header("X-Tree-Bench")!="1") {reply(403,"{}");return;}
    if(!numberArg("on",0,1,on) || !numberArg("rev",1,32767,rev)) {reply(400,"{}");return;}
    if((on && (cloudControlActive() || sprayOwnsControl())) || !setMixer(on,rev)) {reply(409,"{}");return;}
    reply(202,"{}");
  });
  server.on("/api/upper",HTTP_POST,handleUpper);
  server.on("/api/actuator/test",HTTP_POST,handleActuatorTest);
  /* Any AP client may stop; stopping never requires an ownership token. */
  server.on("/api/stop",HTTP_POST,[](){
    if(token) lastControlStop="browser_stop";
    sprayOperatorStop();
    stopAll();reply(200,"{\"stopped\":true}");
  });
  server.on("/api/status",HTTP_GET,[](){
    static const uint32_t sessionId=esp_random();
    String data=controlStatusJSON();
    data.remove(data.length()-1);
    reply(200,data+",\"boot_id\":"+String(sessionId)+"}");
  });
  server.on("/api/spray",HTTP_GET,[](){reply(200,sprayJSON());});
  server.on("/api/spray",HTTP_POST,sprayRequest);
#ifdef TREE_CAMERA_STM32_HUB
  server.on("/film.js",HTTP_GET,[](){
    server.sendHeader("Cache-Control","no-store");server.sendHeader("Content-Encoding","gzip");
    server.send_P(200,"text/javascript; charset=utf-8",(const char *)FILM_JS,sizeof FILM_JS);
  });
  server.on("/single/",HTTP_GET,[](){
    server.sendHeader("Cache-Control","no-store");server.sendHeader("Content-Encoding","gzip");
    server.send_P(200,"text/html; charset=utf-8",(const char *)SINGLE_TREE_HTML,sizeof SINGLE_TREE_HTML);
  });
  server.on("/tree-align/",HTTP_GET,[](){
    server.sendHeader("Cache-Control","no-store");
    server.sendHeader("Content-Encoding","gzip");
    server.send_P(200,"text/html; charset=utf-8",(const char *)TREE_ALIGN_HTML,sizeof TREE_ALIGN_HTML);
  });
  server.on("/api/tree-align",HTTP_GET,alignPreviewRequest);
#endif
  otaRoutes();
  server.on("/vision-preview.js",HTTP_GET,[](){
    server.sendHeader("Cache-Control","no-store");server.sendHeader("Content-Encoding","gzip");
    server.send_P(200,"text/javascript; charset=utf-8",(const char*)VISION_PREVIEW_JS,sizeof(VISION_PREVIEW_JS));
  });
  sensorsStart();sensorRoutes();visionRoutes();
  server.onNotFound([](){reply(404,"{\"error\":\"not found\"}");});
  server.begin();Serial.print("Open http://");Serial.println(WiFi.softAPIP());
#ifdef TREE_CAMERA_STM32_HUB
  cloudStart();
#endif
  Serial.printf("Firmware %s; %s; slot=0x%lx\n",FW_VERSION,RC_OTA_MARKER,
    (unsigned long)esp_ota_get_running_partition()->address);
}
static void receiveSTM() {
  // HardwareSerial::read(buffer, size) uses a zero timeout. Keep the existing
  // service budget but avoid locking and re-querying the driver for each byte.
  uint8_t bytes[128];rc_frame_t f;
  const size_t count=stm.read(bytes,sizeof bytes);
  uartBytes+=count;
  for(size_t i=0;i<count;++i) {
    if(!rc_feed(&parser,bytes[i],&f)) continue;
    uartFrames++;
    sensorReceive(f);
    spraySnapshot(f);
    if(f.type==RC_STATUS_ENCODER_12 || f.type==RC_STATUS_ENCODER_34) {
      const unsigned pair=(unsigned)(f.type-RC_STATUS_ENCODER_12);
      wheelSpeed[pair*2u]=f.left;wheelSpeed[pair*2u+1]=f.right;wheelSpeedAt[pair]=millis();
    }
    if(f.type==RC_STATUS_ENCODER_MODE && f.left>=RC_WHEEL_OFF && f.left<=RC_WHEEL_CLOSED_LOOP &&
       f.right>=0 && f.right<=15) {
      wheelResetAck=f.seq;wheelMode=(uint8_t)f.left;wheelFault=(uint8_t)f.right;wheelModeAt=millis();wheelModeSeen=true;
    }
#ifdef TREE_CAMERA_STM32_HUB
    if(f.type==STM32_IAP_STATUS && (f.left==1 || f.left==2) && (f.right>>8)==STM32_OTA_VERSION) {
      mcuIapSlot=(uint8_t)f.left;mcuIapAt=millis();
      mcuIapGeneration=f.seq;mcuIapConfirmed=(f.right&1)!=0;
    }
    if(f.type==STM32_IAP_ACK || f.type==STM32_IAP_HELLO) {
      iapReply=f;++iapReplyCount;
    }
#endif
    if(f.type==RC_STATUS_ACTUATOR && (f.right&0xff00)==RC_TEST_TAG && f.left>=0 && f.left<=RC_TEST_SLIDE_HOLD_B) {
      seenTest=true;lastTestMCU=millis();mcuTestFlags=(uint16_t)f.right;mcuTestMode=(uint8_t)f.left;mcuTestSeq=f.seq;
      if(testPending && f.seq==pendingTestSeq) testPending=false;
    }
    if(f.type==RC_STATUS_DRIVE_LIMIT && f.left>0 && f.left<=RC_MAX_DUTY && f.right==0) {
      mcuDriveLimit=f.left;lastDriveLimit=millis();
    }
    if(f.type==RC_STATUS_SERVO_TX && f.right==0 &&
       (f.left==0 || (f.left>=600 && f.left<=2400))) {
      mcuServoTxCount=f.seq;mcuServoTarget=(uint16_t)f.left;
      seenServoReport=true;lastServoReport=millis();
    }
    if(f.type==RC_STATUS_UPPER && f.right==RC_UPPER_STATUS_TAG && f.left>=0 && f.left<=3) {
      seenUpper=true;lastUpperMCU=millis();mcuUpperMask=(uint8_t)f.left;mcuUpperSeq=f.seq;
    }
    if(f.type==RC_STATUS_UPPER_GPIO && !(f.left&~(RC_MIXER_CAP|3)) && f.right>=0 && f.right<=3) {
      mixerRev=(f.left&RC_MIXER_CAP)?f.seq:0;
      seenUpperGPIO=true;lastUpperGPIO=millis();mcuUpperLatch=(uint8_t)f.left;mcuUpperPins=(uint8_t)f.right;
    }
    if(f.type==RC_STATUS_DISARMED || f.type==RC_STATUS_ARMED || f.type==RC_STATUS_ESTOP) {
      seenMCU=true;lastMCU=millis();mcuArmed=f.type==RC_STATUS_ARMED;
      mcuStatusSeq=f.seq;
      mcuEstop=f.type==RC_STATUS_ESTOP;mcuLeft=f.left;mcuRight=f.right;
      // A report queued before this ARM must not confirm the new session.
      if(mcuArmed && awaitingArm && (int16_t)(f.seq-armSeq)>=0) awaitingArm=false;
    }
  }
}
void loop() {
  receiveSTM();
  static uint32_t mixerStopAt=0;
  if(otaLocked && mixerRev && (mcuUpperLatch&RC_UPPER_MIXER) && (uint32_t)(millis()-mixerStopAt)>80) {
    mixerStopAt=millis();sendFrame(RC_MIXER_SET,0,mixerRev);
  }
  otaService();
  sensorPreviewTick();
  uint32_t now=millis();
#ifdef TREE_CAMERA_STM32_HUB
  cloudTick(now);
#endif
  if(token) {
    const char *reason=nullptr;
    const bool testTimedOut=testPending && (uint32_t)(now-testQueuedAt)>=400u;
    if(mcuEstop) reason="estop";
    else if(!mcuLive()) reason="stm32_offline";
    else if((!mcuArmed && !awaitingArm) || (awaitingArm && (uint32_t)(now-armedAt)>250u))
      reason="stm32_not_armed";
    else if((upperMask && !upperLive()) || (testMotionActive() && (!testLive() || testTimedOut)))
      reason="actuator_feedback";
    else if(!driveWithinLimit(leftDuty,rightDuty)) reason="drive_limit_changed";
    else if(webLeaseExpired(now,false)) reason="web_lease_expired";
    if(reason) {lastControlStop=reason;stopAll();}
  }
  if((uint32_t)(now-lastRelay)>=50u) {
    lastRelay=now;
    if(!sprayRelay(now)) {
      if(token && !awaitingArm) {sendFrame(RC_DRIVE,leftDuty,rightDuty);sendUpper();}
      else if(!token) {
#ifdef TREE_CAMERA_STM32_HUB
      if(!cloudRelay()) sendFrame(RC_STOP);
#else
      sendFrame(RC_STOP);
#endif
      }
    }
  }
  static uint32_t maxHttpMs=0;
#ifdef TREE_CAMERA_STM32_HUB
  alignObserve(millis());
#endif
  const uint32_t httpStart=millis();
  server.handleClient();
  const uint32_t httpElapsed=millis()-httpStart;
  if(httpElapsed>maxHttpMs) maxHttpMs=httpElapsed;
#ifdef TREE_CAMERA_STM32_HUB
  cameraSerialDiagnostic();
#endif
  static uint32_t lastLog=0;static bool bootValidated=false;
  if(!bootValidated && now>2500u
#ifdef TREE_CAMERA_STM32_HUB
     && !cloudOtaTrial()
#endif
     ) {
    esp_ota_img_states_t state;
    const esp_partition_t *running=esp_ota_get_running_partition();
    if(esp_ota_get_state_partition(running,&state)==ESP_OK && state==ESP_OTA_IMG_PENDING_VERIFY) {
      if(esp_ota_mark_app_valid_cancel_rollback()==ESP_OK) Serial.println("OTA boot self-check accepted");
    }
    bootValidated=true;
  }
  if((uint32_t)(now-lastLog)>2000u) {
    lastLog=now;
    Serial.printf("STATUS fw=%s online=%u armed=%u estop=%u L=%d R=%d ota_lock=%u slot=0x%lx\n",
      FW_VERSION,mcuLive(),mcuArmed,mcuEstop,mcuLeft,mcuRight,otaLocked,
      (unsigned long)esp_ota_get_running_partition()->address);
    Serial.printf("UART rx=%lu frames=%lu baud=%lu pins=%d/%d\n",(unsigned long)uartBytes,
      (unsigned long)uartFrames,(unsigned long)stm.baudRate(),uart_get_RxPin(1),uart_get_TxPin(1));
    Serial.printf("HTTP idle_drops=%lu max_service_ms=%lu last_stop=%s\n",
      (unsigned long)server.emptyConnectionsDropped,(unsigned long)maxHttpMs,lastControlStop);
    Serial.printf("ACTUATOR requests=%lu forwarded=%lu mode=%u flags=0x%04x pending=%u\n",
      (unsigned long)actuatorRequests,(unsigned long)actuatorForwards,
      (unsigned)mcuTestMode,(unsigned)mcuTestFlags,(unsigned)testPending);
#ifdef TREE_CAMERA_STM32_HUB
    cloudDiagnostic();
#endif
    maxHttpMs=0;
  }
  delay(1);
}
