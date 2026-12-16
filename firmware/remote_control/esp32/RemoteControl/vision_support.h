#pragma once
#ifdef TREE_CAMERA_STM32_HUB
#include "brown_vision.h"
#include "src/brown_profile.h"
static bool visionReady=false;
static void visionBeginMaintenance() {brown_vision_select(0);}
/* Observation only. No motor/upper command is sent from this module. */
static String visionStatusJSON() {
 brown_vision_stats_t b{};brown_vision_stats(&b);const uint32_t now=millis();
 const bool fresh=b.frame_valid && b.camera==2 && b.center.sequence==b.last_frame && b.center.seen && b.center.valid && now-b.center.at_ms<RC_VISUAL_STILL_MS;
 const bool exact=fresh && b.center.exact;
 const bool detected=b.detection_valid && now-b.source_at_ms<RC_VISUAL_STILL_MS;
 String j=String("{\"available\":")+(visionReady?"true":"false")+
  ",\"camera\":"+String(b.camera)+",\"local_camera\":"+String(lanPreviewCamera())+
  ",\"local_preview\":"+(lanPreviewActive()?"true":"false")+
  ",\"profile\":\"" BROWN_PROFILE_ID "\",\"frame\":"+String(b.last_frame)+
  ",\"width\":"+String(b.width)+",\"height\":"+String(b.height)+
  ",\"candidates\":"+String(b.candidates)+",\"ambiguous\":"+(b.ambiguous?"true":"false")+
  ",\"detected\":"+(detected?"true":"false")+",\"alignment_enabled\":"+(b.camera==2?"true":"false")+
  ",\"fresh\":"+(fresh?"true":"false")+",\"exact\":"+(exact?"true":"false")+
  ",\"coordinate_frame\":\"display_rotate180\",\"center_basis\":\"horizontal_bbox\""+
  ",\"band_permille\":"+String(RC_VISUAL_CENTER_BAND_PERMILLE)+
  ",\"reference_bp\":"+String(RC_VISUAL_CENTER_REFERENCE_BP)+
  ",\"reference_x\":"+String(rc_visual_reference_x2(b.width)*.5f,2)+
  ",\"required_frames\":"+String(RC_VISUAL_CENTER_FRAMES)+",\"streak\":"+String(b.center.streak)+
  ",\"centered\":"+(fresh && rc_visual_preview_aligned(&b.center,now)?"true":"false")+
  ",\"observation_only\":true,\"auto_stop\":false,\"auto_drive\":false"+
  ",\"image_prepared\":"+(b.image_prepared?"true":"false")+
  ",\"source_age_ms\":"+(b.frame_valid?String(now-b.source_at_ms):String("null"))+
  ",\"process_ms\":"+String(b.process_ms)+",\"age_ms\":"+(b.center.seen?String(now-b.center.at_ms):String("null"));
 if(fresh) {
  const auto &box=b.center.box;
  j+=",\"bbox\":["+String(b.width-box.x-box.w)+","+String(b.height-box.y-box.h)+","+String(box.w)+","+String(box.h)+"]"+
     ",\"center_x\":"+String(b.width-box.x-box.w*.5f,2)+",\"frame_center_x\":"+String(b.width*.5f,2)+
     ",\"error_px\":"+String((2*(int)b.width-2*(int)box.x-(int)box.w-(int)rc_visual_reference_x2(b.width))*.5f,2);
 } else if(b.camera==1 && detected) {
  j+=",\"bbox\":["+String(b.width-b.x-b.w)+","+String(b.height-b.y-b.h)+","+String(b.w)+","+String(b.h)+"]"+
     ",\"center_x\":"+String(b.width-b.x-b.w*.5f,2)+",\"frame_center_x\":null,\"error_px\":null";
 } else j+=",\"bbox\":null,\"center_x\":null,\"frame_center_x\":null,\"error_px\":null";
 return j+"}";
}
static void visionRoutes() {
 server.on("/api/vision/status",HTTP_GET,[](){
  // Only the owner of this exact feed can renew it without downloading video.
  if(server.hasArg("lease") || server.hasArg("id")){
   long key,id;
   if(!numberArg("lease",1,0x7fffffffL,key) || !numberArg("id",0,1,id) || !renewLanPreview((uint32_t)key,(int)id)){
    reply(409,"{\"error\":\"相机会话已结束，请重新预览\"}");return;
   }
  }
  reply(200,visionStatusJSON());
 });
 server.on("/api/vision/stop",HTTP_POST,[](){
  // Reject stale 0.7.49/0.7.50 pages as well: an old tab cannot enable
  // automatic stopping in the observation-only release.
  reply(410,"{\"error\":\"本版仅显示识别和对齐提示，自动停车暂不开放\"}");
 });
}
#else
static void visionBeginMaintenance() {}
static void visionRoutes() {}
#endif
