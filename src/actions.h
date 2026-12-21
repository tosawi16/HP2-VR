#pragma once
// SteamVR Input: buttons and sticks come from actions (hp2vr_actions.json next to HP2VR.exe), so they can be rebound in
// SteamVR's controller settings. Default bindings for Touch, Index and Vive keep HP2VR's layout. If the manifest cannot be
// loaded, Bridge reads the controllers directly as before. Action and binding layout follows The-Logeen/HP2VR (MIT).
#include "openvr.h"
struct Actions {
 bool on=false;
 vr::VRActionSetHandle_t set=0;
 vr::VRActionHandle_t move=0,turn=0,sprint=0,jump=0,spell=0,cast=0,leftTrigger=0,leftGrip=0;
 vr::VRActionHandle_t pause=0,potion=0;
 struct State{
  double lx=0,ly=0,rx=0,ry=0,cast=0,leftTrigger=0;
  bool jump=false,spell=false,sprint=false,leftGrip=false,pause=false;
  bool triggerValid[2]={},pauseValid=false;
  bool potion=false,potionValid=false;
 };
 const char* init(){
  auto in=vr::VRInput();if(!in)return "Controls: SteamVR Input unavailable, reading controllers directly";
  char path[MAX_PATH];DWORD n=GetModuleFileNameA(nullptr,path,MAX_PATH);char* slash=strrchr(path,'\\');
  if(!n||!slash)return "Controls: no module path, reading controllers directly";
  strcpy_s(slash+1,MAX_PATH-(slash+1-path),"hp2vr_actions.json");
  if(GetFileAttributesA(path)==INVALID_FILE_ATTRIBUTES)return "Controls: hp2vr_actions.json missing, reading controllers directly";
  if(in->SetActionManifestPath(path))return "Controls: SteamVR refused hp2vr_actions.json, reading controllers directly";
  bool ok=!in->GetActionSetHandle("/actions/main",&set);
  struct{const char* name;vr::VRActionHandle_t* h;}list[]={{"move",&move},{"turn",&turn},{"sprint",&sprint},{"jump",&jump},
   {"spell",&spell},{"cast",&cast},{"left_trigger",&leftTrigger},{"left_grip",&leftGrip}};
  for(auto& a:list){char p[64];snprintf(p,sizeof(p),"/actions/main/in/%s",a.name);ok=!in->GetActionHandle(p,a.h)&&ok;}
  if(!ok)return "Controls: SteamVR action handles missing, reading controllers directly";
  in->GetActionHandle("/actions/main/in/pause",&pause);
  in->GetActionHandle("/actions/main/in/potion",&potion);
  on=true;return "Controls: SteamVR Input (rebind in SteamVR > Controllers > HP2 VR)";
 }
 State read(){
  State s;auto in=vr::VRInput();
  vr::VRActiveActionSet_t active={};active.ulActionSet=set;
  if(!on||in->UpdateActionState(&active,sizeof(active),1))return s;
  vr::InputAnalogActionData_t a;vr::InputDigitalActionData_t d;
  auto analog=[&](vr::VRActionHandle_t h){return !in->GetAnalogActionData(h,&a,sizeof(a),vr::k_ulInvalidInputValueHandle)&&a.bActive;};
  auto digital=[&](vr::VRActionHandle_t h){return !in->GetDigitalActionData(h,&d,sizeof(d),vr::k_ulInvalidInputValueHandle)&&d.bActive&&d.bState;};
  if(analog(move)){s.lx=a.x;s.ly=a.y;}
  if(analog(turn)){s.rx=a.x;s.ry=a.y;}
  if(analog(cast)){s.cast=a.x;s.triggerValid[1]=true;}
  if(analog(leftTrigger)){s.leftTrigger=a.x;s.triggerValid[0]=true;}
  s.pauseValid=pause&&!in->GetDigitalActionData(pause,&d,sizeof(d),vr::k_ulInvalidInputValueHandle)&&d.bActive;
  s.pause=s.pauseValid&&d.bState;
  s.potionValid=potion&&!in->GetDigitalActionData(potion,&d,sizeof(d),vr::k_ulInvalidInputValueHandle)&&d.bActive;
  s.potion=s.potionValid&&d.bState;
  s.jump=digital(jump);s.spell=digital(spell);s.sprint=digital(sprint);s.leftGrip=digital(leftGrip);
  return s;
 }
};
