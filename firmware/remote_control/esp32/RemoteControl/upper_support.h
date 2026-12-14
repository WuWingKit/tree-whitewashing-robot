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
static bool testMotionActive() {return testBusy();}
static bool mixerLive() {
  return mixerRev && upperLive() && (uint32_t)(millis()-lastUpperGPIO)<MCU_LEASE_MS;
}
static bool setMixer(int on,int rev) {
  if(otaLocked || mcuEstop || !mixerLive() || rev!=mixerRev || (on!=0 && on!=1)) return false;
  sendFrame(RC_MIXER_SET,on,rev);
  return true;
}
static bool upperMaintenanceReady() {
#if ROBOT_HAS_UPPER_ACTUATORS
  return (!mixerRev || (mixerLive() && (int32_t)(lastUpperGPIO-otaPreparedAt)>=0 &&
    !((mcuUpperLatch|mcuUpperPins)&RC_UPPER_MIXER))) && upperLive() && !mcuUpperMask && (int32_t)(lastUpperMCU-otaPreparedAt)>=0 &&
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
    ",\"mixer_requested\":"+(((mixerRev?mcuUpperLatch:upperMask)&RC_UPPER_MIXER)?"true":"false")+
    ",\"pump_requested\":"+((upperMask&RC_UPPER_PUMP)?"true":"false")+
    ",\"mixer_independent\":"+(mixerRev?"true":"false")+",\"mixer_rev\":"+String(mixerRev)+
    ",\"mixer_output\":"+((mixerRev?gpio:live)?String(((mixerRev?mcuUpperLatch:mcuUpperMask)&RC_UPPER_MIXER)?"true":"false"):String("null"))+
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
  mask=(uint8_t)((mixer && !mixerRev?RC_UPPER_MIXER:0u)|(pump?RC_UPPER_PUMP:0u));
  return true;
}
static String testJSON() {
  bool live=testLive();
  const bool servoReport=live && seenServoReport && (uint32_t)(millis()-lastServoReport)<600u;
  return String("{\"available\":")+(live?"true":"false")+
    ",\"protocol\":"+(live?"\"" RC_ACTUATOR_PROTOCOL "\"":"null")+
    ",\"pending\":"+(testPending?"true":"false")+
    ",\"mode\":"+(live?String(mcuTestMode):String("null"))+
    ",\"servo\":"+((live && (mcuTestFlags&RC_TEST_SERVO_READY))?"true":"false")+
    ",\"servo_tx_count\":"+(servoReport?String(mcuServoTxCount):String("null"))+
    ",\"servo_target\":"+(servoReport && mcuServoTarget?String(mcuServoTarget):String("null"))+
    ",\"servo_hold\":"+((live && (mcuTestFlags&RC_TEST_SERVO_READY))?"true":"false")+
    ",\"slide_hold\":"+((live && (mcuTestFlags&RC_TEST_SLIDE_HOLD_READY))?"true":"false")+
    ",\"slide\":"+((live && (mcuTestFlags&RC_TEST_SLIDE_READY))?"true":"false")+"}";
}

static void handleActuatorTest() {
  ++actuatorRequests;
  if(otaLocked) {reply(423,"{\"error\":\"firmware maintenance lock\"}");return;}
  long t,s,mode,value=0,confirmed;
  if(!numberArg("token",1,2147483647L,t) || !numberArg("seq",1,2147483647L,s) ||
     !numberArg("mode",RC_TEST_IDLE,RC_TEST_SLIDE_HOLD_B,mode) || mode==RC_TEST_SERVO_ONCE) {
    reply(400,"{\"error\":\"invalid test request\"}");return;
  }
  bool servo=mode==RC_TEST_SERVO;
  bool slide=mode==RC_TEST_SLIDE_A || mode==RC_TEST_SLIDE_B;
  bool hold=mode==RC_TEST_SLIDE_HOLD_A || mode==RC_TEST_SLIDE_HOLD_B;
  if(servo && (!numberArg("value",-1,1,value) || !value || !numberArg("servo_confirmed",1,1,confirmed))) {
    reply(400,"{\"error\":\"confirm unloaded serial servo and select a direction\"}");return;
  }
  if(slide) {
    if(!numberArg("value",1,RC_TEST_SLIDE_MAX_STEPS,value)) {
      reply(400,"{\"error\":\"滑台单次点动须为 1 至 40 个脉冲\"}");return;
    }
  }
  if(hold && !numberArg("value",RC_TEST_SLIDE_MIN_HZ,RC_TEST_SLIDE_MAX_HZ,value)) {
    reply(400,"{\"error\":\"滑台频率须在 16 至 3600 Hz 范围内\"}");return;
  }
  const uint32_t now=millis();
  if(!token || (uint32_t)t!=token || (uint32_t)s<=lastWebSeq ||
     webLeaseExpired(now,false) || !mcuArmed || !mcuLive() || mcuEstop || awaitingArm) {
    reply(409,"{\"error\":\"遥控会话已结束或 STM32 未启用\"}");return;
  }
  const bool chassisActive=leftDuty || rightDuty || mcuLeft || mcuRight || upperMask || mcuUpperMask;
  const char *actuatorError=nullptr;
  if(chassisActive) actuatorError="请先停车并关闭水泵、搅拌器。";
  else if(!testLive() || !upperLive()) actuatorError="执行机构状态回报中断。";
  else if((servo || slide || hold) && webLeaseExpired(now,true)) actuatorError="点动指令已过期，请松手后再按。";
  else if(mode!=RC_TEST_IDLE && mcuTestMode && mcuTestMode!=mode)
    actuatorError="另一项执行机构测试尚未结束。";
  else if(servo && !(mcuTestFlags&RC_TEST_SERVO_READY)) actuatorError="STM32 未报告串口舵机点动功能。";
  else if(slide && !(mcuTestFlags&RC_TEST_SLIDE_READY))
    actuatorError="STM32 未报告滑台有限脉冲点动功能。";
  else if(hold && !(mcuTestFlags&RC_TEST_SLIDE_HOLD_READY))
    actuatorError="STM32 未报告滑台长按功能。";

  if(actuatorError) {
    if(!chassisActive) {
      lastPC=now;lastWebSeq=(uint32_t)s;
      if(testPending || mcuTestMode!=RC_TEST_IDLE) {
        testPending=false;sendFrame(RC_ACTUATOR,RC_TEST_IDLE,0);
      }
      sendFrame(RC_DRIVE);sendUpper();
    }
    replyControlAck(200,actuatorError);return;
  }
  if(mode==RC_TEST_IDLE) {
    lastPC=now;lastWebSeq=(uint32_t)s;testPending=false;
    sendFrame(RC_ACTUATOR,RC_TEST_IDLE,0);replyControlAck(202);return;
  }
  lastPC=now;lastWebSeq=(uint32_t)s;
  sendFrame(RC_DRIVE);sendUpper();
  if(testPending) {replyControlAck(202);return;}
  const uint16_t sent=sendFrame(RC_ACTUATOR,(int16_t)mode,(int16_t)value);
  ++actuatorForwards;
  if(!testBusy()) {
    pendingTestSeq=sent;testQueuedAt=lastPC;testPending=true;
  }
  replyControlAck(202);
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
  if(webLeaseExpired(millis(),mask!=0) || !mcuLive() || mcuEstop ||
     !mcuArmed || awaitingArm || !upperLive()) {
    stopAll();reply(409,"{\"error\":\"arm and connect compatible STM32 firmware first\"}");return;
  }
  if(mask && testBusy()) {reply(409,"{\"error\":\"actuator test in progress\"}");return;}
  lastPC=millis();lastWebSeq=(uint32_t)s;upperMask=mask;
  sendFrame(RC_DRIVE,leftDuty,rightDuty);sendUpper();
  reply(202,String("{\"accepted\":true,\"requested_mask\":")+String(upperMask)+"}");
}
