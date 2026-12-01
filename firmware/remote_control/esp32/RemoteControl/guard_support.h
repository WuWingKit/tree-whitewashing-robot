#pragma once
#include "src/rc_sensor_guard.h"
static uint16_t mcuGuardFlags=0;
static unsigned mcuGuardReason=RC_GUARD_UNCONFIGURED;
static uint32_t lastGuardMCU=0;
static bool seenGuard=false;
static uint16_t mcuClampUS=0,mcuClampSeq=0;
static uint32_t lastClampMCU=0;
static bool seenClamp=false;
static bool clampLive() {return mcuLive() && seenClamp && (uint32_t)(millis()-lastClampMCU)<MCU_LEASE_MS;}
static String clampJSON() {
  const bool live=clampLive();
  return String("{\"available\":")+(live?"true":"false")+
    ",\"holding\":"+((live && mcuClampUS)?"true":"false")+
    ",\"pulse_us\":"+(live?String(mcuClampUS):String("null"))+
    ",\"report_seq\":"+String(mcuClampSeq)+",\"feedback\":\"PWM command only, no measured angle\"}";
}
static bool guardLive() {
  return mcuLive() && seenGuard && (uint32_t)(millis()-lastGuardMCU)<MCU_LEASE_MS;
}
static String sensorGuardJSON() {
  bool live=guardLive();
  return String("{\"available\":")+(live?"true":"false")+
    ",\"configured\":"+((live && (mcuGuardFlags&RC_GUARD_CONFIGURED))?"true":"false")+
    ",\"enabled\":"+((live && (mcuGuardFlags&RC_GUARD_ENABLED))?"true":"false")+
    ",\"drive_ok\":"+((live && (mcuGuardFlags&RC_GUARD_DRIVE_OK))?"true":"false")+
    ",\"spray_ok\":"+((live && (mcuGuardFlags&RC_GUARD_SPRAY_OK))?"true":"false")+
    ",\"reason\":"+(live?String(mcuGuardReason):String("null"))+
    ",\"flags\":"+String(mcuGuardFlags)+",\"report_age_ms\":"+
    (seenGuard?String(millis()-lastGuardMCU):String("null"))+"}";
}
static void handleGuardConfigure() {
  if(otaLocked) {reply(423,"{\"error\":\"firmware maintenance lock\"}");return;}
  long calibrated,values[7]={0};
  if(!numberArg("calibrated",1,1,calibrated) ||
     !numberArg("target_min",20,254,values[1]) || !numberArg("target_max",21,255,values[2]) ||
     !numberArg("front_min",20,255,values[3]) || !numberArg("rear_min",20,255,values[4]) ||
     !numberArg("max_age_ms",50,500,values[5]) || !numberArg("spread_mm",1,30,values[6]) || values[1]>=values[2]) {
    reply(400,"{\"error\":\"measured guard calibration required; invalid bounds\"}");return;
  }
  if(!guardLive() || token || mcuArmed || mcuLeft || mcuRight || mcuUpperMask || testBusy()) {
    reply(409,"{\"error\":\"stop and disarm before guard configuration; matching STM32 required\"}");return;
  }
  seenGuard=false;
  sendFrame(RC_GUARD_ENABLE,0,0);sendFrame(RC_GUARD_CONFIG,RC_GCFG_RESET,0);
  for(unsigned i=1;i<=6;i++) sendFrame(RC_GUARD_CONFIG,(int16_t)i,(int16_t)values[i]);
  sendFrame(RC_GUARD_CONFIG,RC_GCFG_COMMIT,1);sendFrame(RC_GUARD_ENABLE,1,0);
  reply(202,"{\"accepted\":true,\"note\":\"wait for fresh STM32 configured/enabled report\"}");
}
static void handleWork() {
  if(otaLocked) {reply(423,"{\"error\":\"firmware maintenance lock\"}");return;}
  long t,s,steps,direction,spray,calibrated,clamp;
  if(!numberArg("token",1,2147483647L,t) || !numberArg("seq",1,2147483647L,s) ||
     !numberArg("steps",1,RC_WORK_MAX_STEPS,steps) || !numberArg("direction",0,1,direction) ||
     !numberArg("spray",0,1,spray) || !numberArg("motion_calibrated",1,1,calibrated) ||
     !numberArg("clamp_confirmed",1,1,clamp)) {
    reply(400,"{\"error\":\"calibrated travel, clamp confirmation and bounded steps required\"}");return;
  }
  if(!token || (uint32_t)t!=token || (uint32_t)s<=lastWebSeq ||
     (uint32_t)(millis()-lastPC)>=PC_LEASE_MS || !mcuArmed || awaitingArm || mcuEstop ||
     !testLive() || !upperLive() || !guardLive() || !(mcuGuardFlags&RC_GUARD_SPRAY_OK) ||
     !(mcuGuardFlags&RC_GUARD_ENABLED) || !(mcuTestFlags&RC_TEST_SLIDE_READY) ||
     (mcuTestFlags&(RC_TEST_LIMIT_LOW|RC_TEST_LIMIT_HIGH)) || testBusy() ||
     !clampLive() || !mcuClampUS || leftDuty || rightDuty || mcuLeft || mcuRight || upperMask || mcuUpperMask) {
    reply(409,"{\"error\":\"guard, limits, stopped chassis and fresh armed session required\"}");return;
  }
  lastPC=millis();lastWebSeq=(uint32_t)s;
  sendFrame(RC_DRIVE);sendUpper();
  pendingTestSeq=sendFrame(RC_WORK,(int16_t)steps,(int16_t)(direction+2*spray));
  testQueuedAt=lastPC;testPending=true;
  reply(202,String("{\"accepted\":true,\"report_seq\":")+String(pendingTestSeq)+"}");
}
static void handleClamp() {
  if(otaLocked) {reply(423,"{\"error\":\"firmware maintenance lock\"}");return;}
  long t,s,pulse,calibrated,confirmed;
  if(!numberArg("token",1,2147483647L,t) || !numberArg("seq",1,2147483647L,s) ||
     !numberArg("pulse_us",RC_TEST_SERVO_MIN_US,RC_TEST_SERVO_MAX_US,pulse) ||
     !numberArg("motion_calibrated",1,1,calibrated) || !numberArg("pwm_confirmed",1,1,confirmed)) {
    reply(400,"{\"error\":\"calibrated three-wire PWM endpoint required\"}");return;
  }
  if(!token || (uint32_t)t!=token || (uint32_t)s<=lastWebSeq ||
     (uint32_t)(millis()-lastPC)>=PC_LEASE_MS || !mcuArmed || awaitingArm || mcuEstop ||
     !testLive() || !upperLive() || !guardLive() || !clampLive() ||
     !(mcuGuardFlags&RC_GUARD_SPRAY_OK) || !(mcuGuardFlags&RC_GUARD_ENABLED) ||
     !(mcuTestFlags&RC_TEST_SLIDE_READY) || testBusy() || leftDuty || rightDuty || mcuLeft || mcuRight || upperMask || mcuUpperMask) {
    reply(409,"{\"error\":\"calibrated guard, checked limits and stopped outputs required\"}");return;
  }
  lastPC=millis();lastWebSeq=(uint32_t)s;sendFrame(RC_DRIVE);sendUpper();
  uint16_t seq=sendFrame(RC_CLAMP,(int16_t)pulse,1);
  reply(202,String("{\"accepted\":true,\"report_seq\":")+String(seq)+"}");
}
static void guardRoutes() {
  server.on("/api/guard/configure",HTTP_POST,handleGuardConfigure);
  server.on("/api/work",HTTP_POST,handleWork);
  server.on("/api/clamp",HTTP_POST,handleClamp);
  server.on("/api/guard/disable",HTTP_POST,[](){
    if(otaLocked || !guardLive() || token || mcuArmed || mcuLeft || mcuRight || mcuUpperMask || testBusy()) {
      reply(409,"{\"error\":\"stop and disarm first\"}");return;
    }
    seenGuard=false;sendFrame(RC_GUARD_ENABLE,0,0);reply(202,"{\"accepted\":true}");
  });
}
