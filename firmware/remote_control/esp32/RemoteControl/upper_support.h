#pragma once
/* Same browser lease and STOP/OTA interlock as the existing chassis controls.
 * Payload is applied by STM32; ESP32 never drives the IRF module directly. */
static bool upperLive() {
  return ROBOT_HAS_UPPER_ACTUATORS && mcuLive() && seenUpper &&
    (uint32_t)(millis()-lastUpperMCU)<MCU_LEASE_MS;
}
static bool testLive() {
  return ROBOT_HAS_UPPER_ACTUATORS && mcuLive() && seenTest && (uint32_t)(millis()-lastTestMCU)<MCU_LEASE_MS;
}
static bool testBusy() {return testPending || mcuTestMode!=RC_TEST_IDLE;}
static bool upperMaintenanceReady() {
#if ROBOT_HAS_UPPER_ACTUATORS
  return upperLive() && !mcuUpperMask && (int32_t)(lastUpperMCU-otaPreparedAt)>=0 &&
    (!seenTest || (testLive() && mcuTestMode==RC_TEST_IDLE && (int32_t)(lastTestMCU-otaPreparedAt)>=0));
#else
  return true;
#endif
}
static void sendUpper() {
#if ROBOT_HAS_UPPER_ACTUATORS
  sendFrame(RC_UPPER,upperMask,0);
#endif
}
static String upperJSON() {
  bool live=upperLive();
  bool gpio=live && seenUpperGPIO && (uint32_t)(millis()-lastUpperGPIO)<MCU_LEASE_MS;
  return String("{\"available\":")+(live?"true":"false")+
    ",\"active_high\":true,\"requested_mask\":"+String(upperMask)+
    ",\"reported_mask\":"+(live?String(mcuUpperMask):String("null"))+
    ",\"mixer_requested\":"+((upperMask&RC_UPPER_MIXER)?"true":"false")+
    ",\"pump_requested\":"+((upperMask&RC_UPPER_PUMP)?"true":"false")+
    ",\"mixer_output\":"+(live?String((mcuUpperMask&RC_UPPER_MIXER)?"true":"false"):String("null"))+
    ",\"pump_output\":"+(live?String((mcuUpperMask&RC_UPPER_PUMP)?"true":"false"):String("null"))+
    ",\"report_seq\":"+String(mcuUpperSeq)+
    ",\"report_age_ms\":"+(seenUpper?String(millis()-lastUpperMCU):String("null"))+
    ",\"gpio_available\":"+(gpio?"true":"false")+
    ",\"gpio_latch_mask\":"+(gpio?String(mcuUpperLatch):String("null"))+
    ",\"gpio_pin_mask\":"+(gpio?String(mcuUpperPins):String("null"))+
    ",\"mixer_pin\":\"PA4\",\"pump_pin\":\"PG12\""+
    ",\"feedback\":\"MCU command, ODR latch and IDR pin only; no load-voltage/current/motion feedback\"}";
}
static bool readUpperRequest(uint8_t &mask) {
  /* Old drive pages omit both arguments: always clear upper outputs. */
  mask=0;
  if(!server.hasArg("mixer") && !server.hasArg("pump")) return true;
  long mixer,pump;
  if(!numberArg("mixer",0,1,mixer) || !numberArg("pump",0,1,pump)) {
    reply(400,"{\"error\":\"mixer and pump must both be 0 or 1\"}");return false;
  }
  mask=(uint8_t)((mixer?RC_UPPER_MIXER:0u)|(pump?RC_UPPER_PUMP:0u));
  return true;
}
static String testJSON() {
  bool live=testLive();
  return String("{\"available\":")+(live?"true":"false")+
    ",\"pending\":"+(testPending?"true":"false")+",\"report_seq\":"+String(mcuTestReportSeq)+
    ",\"mode\":"+(live?String(mcuTestMode):String("null"))+
    ",\"pwm\":"+((live && (mcuTestFlags&RC_TEST_PWM_READY))?"true":"false")+
    ",\"slide\":"+((live && (mcuTestFlags&RC_TEST_SLIDE_READY))?"true":"false")+
    ",\"limit_low\":"+(live?String((mcuTestFlags&RC_TEST_LIMIT_LOW)?"true":"false"):String("null"))+
    ",\"limit_high\":"+(live?String((mcuTestFlags&RC_TEST_LIMIT_HIGH)?"true":"false"):String("null"))+
    ",\"low_pin_high\":"+(live?String((mcuTestFlags&RC_TEST_RAW_LOW_HIGH)?"true":"false"):String("null"))+
    ",\"high_pin_high\":"+(live?String((mcuTestFlags&RC_TEST_RAW_HIGH_HIGH)?"true":"false"):String("null"))+"}";
}

static void handleActuatorTest() {
  if(otaLocked) {reply(423,"{\"error\":\"firmware maintenance lock\"}");return;}
  long t,s,mode,value,confirmed;
  if(!numberArg("token",1,2147483647L,t) || !numberArg("seq",1,2147483647L,s) ||
     !numberArg("mode",RC_TEST_SLIDE_A,RC_TEST_LIMITS,mode)) {
    reply(400,"{\"error\":\"invalid test request\"}");return;
  }
  bool servo=mode==RC_TEST_SERVO;
  bool limits=mode==RC_TEST_LIMITS;
  if(!numberArg("value",servo?RC_TEST_SERVO_MIN_US:limits?0:1,servo?RC_TEST_SERVO_MAX_US:limits?0:RC_TEST_MAX_STEPS,value) ||
     (servo && !numberArg("pwm_confirmed",1,1,confirmed))) {
    reply(400,"{\"error\":\"test value out of range or PWM servo not confirmed\"}");return;
  }
  if(!token || (uint32_t)t!=token || (uint32_t)s<=lastWebSeq ||
     (uint32_t)(millis()-lastPC)>=PC_LEASE_MS || !testLive() || !upperLive() || !mcuArmed || mcuEstop || awaitingArm) {
    reply(409,"{\"error\":\"arm and connect compatible STM32 firmware first\"}");return;
  }
  if(testBusy() || leftDuty || rightDuty || mcuLeft || mcuRight || upperMask || mcuUpperMask) {
    reply(409,"{\"error\":\"stop chassis and switch both loads off before jogging\"}");return;
  }
  if((servo && !(mcuTestFlags&RC_TEST_PWM_READY)) ||
     (!servo && !limits && (!(mcuTestFlags&RC_TEST_SLIDE_READY) || (mcuTestFlags&(RC_TEST_LIMIT_LOW|RC_TEST_LIMIT_HIGH))))) {
    reply(409,"{\"error\":\"test unavailable or slide limit active\"}");return;
  }
  lastPC=millis();lastWebSeq=(uint32_t)s;
  sendFrame(RC_DRIVE);sendUpper();
  pendingTestSeq=sendFrame(RC_ACTUATOR,(int16_t)mode,(int16_t)value);testQueuedAt=lastPC;testPending=true;
  reply(202,String("{\"accepted\":true,\"report_seq\":")+String(pendingTestSeq)+"}");
}
static void handleUpper() {
  if(otaLocked) {reply(423,"{\"error\":\"firmware maintenance lock\"}");return;}
  long t,s;uint8_t mask=0;
  if(!numberArg("token",1,2147483647L,t) || !numberArg("seq",1,2147483647L,s) ||
     !server.hasArg("mixer") || !server.hasArg("pump")) {
    reply(400,"{\"error\":\"token, seq, mixer and pump required\"}");return;
  }
  if(!readUpperRequest(mask)) return;
  if(!token || (uint32_t)t!=token || (uint32_t)s<=lastWebSeq) {
    reply(409,"{\"error\":\"expired session or old sequence\"}");return;
  }
  if((uint32_t)(millis()-lastPC)>=PC_LEASE_MS || !mcuLive() || mcuEstop ||
     !mcuArmed || awaitingArm || !upperLive()) {
    stopAll();reply(409,"{\"error\":\"arm and connect compatible STM32 firmware first\"}");return;
  }
  if(mask && testBusy()) {reply(409,"{\"error\":\"actuator test in progress\"}");return;}
  lastPC=millis();lastWebSeq=(uint32_t)s;upperMask=mask;
  sendFrame(RC_DRIVE,leftDuty,rightDuty);sendUpper();
  reply(202,String("{\"accepted\":true,\"requested_mask\":")+String(upperMask)+"}");
}
