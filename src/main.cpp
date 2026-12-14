#define NOMINMAX
#define NOMINMAX
#include <winsock2.h>
#include <windows.h>
#include <d3d11.h>
#include <dwmapi.h>
#include <stdio.h>
#include <wchar.h>
#include <algorithm>
#include <chrono>
#include "openvr.h"
#include "vrinput.h"
#include "display.h"
#include "wgc.h"
#include "portalfix.h"
using namespace vr;
static int opt(const char* key,int def,int lo,int hi){
 int n=GetPrivateProfileIntA("HP2VR",key,def,".\\HP2VR.ini");
 return n<lo?lo:n>hi?hi:n;
}
static bool game(HWND w){
 DWORD pid=0; GetWindowThreadProcessId(w,&pid);
 HANDLE h=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
 if(!h)return false;
 wchar_t path[4096]; DWORD n=4096;
 bool ok=QueryFullProcessImageNameW(h,0,path,&n);
 CloseHandle(h);
 if(!ok)return false;
 auto name=wcsrchr(path,L'\\');
 return name && !_wcsicmp(name+1,L"Game.exe");
}
struct Capture{
 ID3D11Device* device=nullptr; ID3D11DeviceContext* ctx=nullptr;
 ID3D11Texture2D* tex=nullptr;
 ID3D11Texture2D* eyes[2]={};bool have[2]={};HmdMatrix34_t pose[2]={}; HDC dc=CreateCompatibleDC(nullptr); HBITMAP bmp=nullptr; HGDIOBJ old=nullptr;
 void* bits=nullptr; int width=0,height=0;
 // Windows Graphics Capture instead of BitBlt (~25 ms a frame): only new window images are taken, they stay on the GPU,
 // and only the 88x8 tag is read back. BitBlt stays for untagged frames (the 2D screen's menus are drawn on the CPU).
 WindowCapture wgc; ID3D11Texture2D* stage=nullptr; ULONGLONG retryAt=0; int lastGrab=-1;
 // Tag of the newest window image, its eyes copied when tagged; -1 untagged, -3 capture unusable.
 int grab(HWND w,POINT at,Bridge& bridge){
  if(wgc.window!=w){
   if(GetTickCount64()<retryAt)return -3;
   retryAt=GetTickCount64()+2000;
   static int said=-1;int ok=wgc.start(device,w);
   if(said!=ok){said=ok;puts(ok?"Capture: Windows Graphics Capture":"Capture: Windows Graphics Capture unavailable, using BitBlt");}
   if(!ok)return -3;
  }
  if(!stage){
   D3D11_TEXTURE2D_DESC d={};d.Width=88;d.Height=8;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
   d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
   if(FAILED(device->CreateTexture2D(&d,nullptr,&stage)))return -3;
  }
  ID3D11Texture2D* screen=wgc.next();
  if(!screen)return wgc.window?lastGrab:-3;
  // The image covers the window's visible frame; the game draws in its client area.
  RECT fb={};DwmGetWindowAttribute(w,DWMWA_EXTENDED_FRAME_BOUNDS,&fb,sizeof(fb));
  D3D11_TEXTURE2D_DESC sd;screen->GetDesc(&sd);
  int x=at.x-fb.left,y=at.y-fb.top;
  if(x<0||y<0||x+width>int(sd.Width)||y+height>int(sd.Height))return lastGrab=-1;
  D3D11_BOX b={UINT(x),UINT(y),0,UINT(x+88),UINT(y+8),1};
  ctx->CopySubresourceRegion(stage,0,0,0,0,screen,0,&b);
  int tag=-1;D3D11_MAPPED_SUBRESOURCE m;
  if(SUCCEEDED(ctx->Map(stage,0,D3D11_MAP_READ,0,&m))){tag=readTag((unsigned*)m.pData,int(m.RowPitch/4),8);ctx->Unmap(stage,0);}
  if(tag>=0){
   D3D11_BOX all={UINT(x),UINT(y),0,UINT(x+width),UINT(y+height),1};
   int e=(tag>>8)&1;  // eye bit: 1 only for the right eye of sequential frames
   ctx->CopySubresourceRegion(eyes[e],0,0,0,0,screen,0,&all);ctx->Flush();
   have[e]=true;pose[e]=bridge.sent[tag&255];
  }
  return lastGrab=tag;
 }
 bool init(IVRSystem* sys){
  int index=-1;sys->GetDXGIOutputInfo(&index);
  // DXGI 1.1 factory: SteamVR cannot create its sync texture for scene submits otherwise (Submit error 106).
  IDXGIFactory1* factory=nullptr; IDXGIAdapter* adapter=nullptr;
  if(index>=0 && SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory1),(void**)&factory))){
   factory->EnumAdapters(index,&adapter);factory->Release();
  }
  HRESULT hr=D3D11CreateDevice(adapter,adapter?D3D_DRIVER_TYPE_UNKNOWN:D3D_DRIVER_TYPE_HARDWARE,
   nullptr,0,nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&ctx);
  if(adapter)adapter->Release();
  return dc && SUCCEEDED(hr);
 }
 void clear(){
  if(tex){tex->Release();tex=nullptr;}
  for(int e=0;e<2;e++){if(eyes[e])eyes[e]->Release();eyes[e]=nullptr;have[e]=false;}
  if(stage){stage->Release();stage=nullptr;}
  if(bmp){SelectObject(dc,old);DeleteObject(bmp);bmp=nullptr;}
 }
 ~Capture(){clear();wgc.stop();if(dc)DeleteDC(dc);if(ctx)ctx->Release();if(device)device->Release();}
 // Returns the frame tag (eye<<8|id), -1 for an untagged frame, -2 on failure.
 int frame(HWND w,Bridge& bridge,bool stereo){
  RECT r={};GetClientRect(w,&r);
  if(r.right<100||r.bottom<100)return -2;
  if(!tex||width!=r.right||height!=r.bottom){
   clear();width=r.right;height=r.bottom;
   BITMAPINFO bi={};auto &b=bi.bmiHeader;
   b.biSize=sizeof(b);b.biWidth=width;b.biHeight=-height;b.biPlanes=1;b.biBitCount=32;
   bmp=CreateDIBSection(dc,&bi,DIB_RGB_COLORS,&bits,nullptr,0);
   if(!bmp)return -2;
   old=SelectObject(dc,bmp);
   D3D11_TEXTURE2D_DESC d={};d.Width=width;d.Height=height;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
   d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
   if(FAILED(device->CreateTexture2D(&d,nullptr,&tex))||FAILED(device->CreateTexture2D(&d,nullptr,&eyes[0]))||
      FAILED(device->CreateTexture2D(&d,nullptr,&eyes[1])))return -2;
  }
  POINT at={0,0};ClientToScreen(w,&at);
  {int tag=grab(w,at,bridge);if(tag>=0)return tag;}
  lastGrab=-1;
  // Copy from the screen, not the window DC: a DX11 window's DC only holds its last GDI image (the launcher).
  HDC src=GetDC(nullptr);
  if(!src)return -2;
  BOOL ok=BitBlt(dc,0,0,width,height,src,at.x,at.y,SRCCOPY);
  ReleaseDC(nullptr,src);if(!ok)return -2;
  GdiFlush();
  auto pixels=(unsigned*)bits;
  int tag=readTag(pixels,width,height);
  renderUI(dc,pixels,width,height,bridge,stereo&&tag<0);
  // A tagged frame holds both eyes side by side; keep it apart from the overlay texture.
  int e=tag>=0?(tag>>8)&1:0;
  ctx->UpdateSubresource(tag>=0?eyes[e]:tex,0,nullptr,bits,width*4,0);ctx->Flush();
  if(tag>=0){have[e]=true;pose[e]=bridge.sent[tag&255];}
  return tag;
 }
};
static int run(IVRSystem* sys){
 auto o=VROverlay();VROverlayHandle_t id=0;
 if(!o||o->CreateOverlay("hp2vr.tr.view","HP2 VR",&id)){puts("Overlay unavailable. Close other HP2VR sessions.");return 2;}
 Capture c;
 if(!c.init(sys)){puts("D3D11 device unavailable.");return 3;}
 // Motion vignette: a head-locked dark ring 1 m ahead, faded in with the comfort setting while stereo frames show.
 VROverlayHandle_t shade=0;bool shading=false;
 if(!o->CreateOverlay("hp2vr.tr.vignette","HP2 VR vignette",&shade)){
  static unsigned char ring[128*128*4];vignette(ring,128);o->SetOverlayRaw(shade,ring,128,128,4);
  HmdMatrix34_t v={};v.m[0][0]=v.m[1][1]=v.m[2][2]=1;v.m[2][3]=-1;
  o->SetOverlayTransformTrackedDeviceRelative(shade,k_unTrackedDeviceIndex_Hmd,&v);o->SetOverlayWidthInMeters(shade,3.2f);
 }
 auto shadeTo=[&](float f){
  if(!shade)return;
  if((f>.005f)!=shading){shading=f>.005f;if(shading)o->ShowOverlay(shade);else o->HideOverlay(shade);}
  if(shading)o->SetOverlayAlpha(shade,f);
 };
 HmdMatrix34_t m={};m.m[0][0]=m.m[1][1]=m.m[2][2]=1;m.m[2][3]=-1.5f;
 if(o->SetOverlayTransformTrackedDeviceRelative(id,k_unTrackedDeviceIndex_Hmd,&m)||
    o->SetOverlayWidthInMeters(id,opt("WidthCm",270,100,450)/100.f))return 4;
 Bridge bridge;
 bridge.cfg.turn=opt("Turn",1,0,4);bridge.cfg.walk=opt("Walk",2,0,4);bridge.cfg.shade=opt("Vignette",2,0,3);
 bridge.cfg.height=opt("HeightCm",150,120,200);bridge.cfg.sitting=opt("Sitting",0,0,1);
 bridge.portalScale=opt("PortalScale",1000,100,4000);
 bridge.debugMarks=opt("DebugMarks",0,0,4);
 bridge.sequential=opt("Sequential",0,0,1);
 // shortcut: hand fit read from HP2VR.ini for tuning; hard-code it once the hands look right.
 const char* handKeys[8]={"HandPitch","HandYaw","HandRoll","HandMirror","GripX","GripY","GripZ","WandTilt"};
 for(int i=0;i<8;i++)bridge.handFix[i]=opt(handKeys[i],bridge.handFix[i],i==3?0:-65536,i==3?2:65536);
 bool wasPlay=false;
 bool sbs=opt("Stereo",0,0,1),shown=false;
 bool keys[3]={};HWND last=nullptr;bool active=false;
 puts("Focus Game.exe. F8 recenter | F9 stereo | F10 exit");
 int status=0;
 // Status lines for HP2VR.log, printed only when they change.
 auto report=[](const char* s){static char prev[300];if(strcmp(prev,s)){strncpy(prev,s,sizeof(prev)-1);puts(s);}};
 char line[300];ULONGLONG lastTag=0;
 for(;;){
  if(bridge.play){
   auto err=VRCompositor()->WaitGetPoses(nullptr,0,nullptr,0);
   if(err){snprintf(line,sizeof(line),"SteamVR WaitGetPoses error %d",int(err));report(line);}
  }else Sleep(10);
  VREvent_t event;
  while(sys->PollNextEvent(&event,sizeof(event)))if(event.eventType==VREvent_Quit){sys->AcknowledgeQuit_Exiting();return 0;}
  HWND w=GetForegroundWindow();
  if(last!=w){last=w;active=game(w);bridge.idle();
   static DWORD fixed=0;DWORD pid=0;GetWindowThreadProcessId(w,&pid);
   if(active&&pid!=fixed){fixed=pid;puts(portalfix::apply(pid));}}
  bool tapped[3];
  for(int k=0;k<3;k++){bool now=(GetAsyncKeyState(VK_F8+k)&0x8000)!=0;tapped[k]=now&&!keys[k];keys[k]=now;}
  if(tapped[2])break;
  if(!active||IsIconic(w)){
   char title[120]="";GetWindowTextA(w,title,sizeof(title));
   snprintf(line,sizeof(line),"VR paused: the game window is not in front (front: \"%s\")",title);report(line);
   if(shown)o->HideOverlay(id);
   shadeTo(0);shown=false;bridge.idle();Sleep(35);continue;
  }
  RECT area={};GetClientRect(w,&area);
  double aspect=area.bottom?double(area.right)/area.bottom:1.33;
  float raw[2][4],box[2][4];
  for(int e=0;e<2;e++)sys->GetProjectionRaw(EVREye(e),&raw[e][0],&raw[e][1],&raw[e][2],&raw[e][3]);
  static bool rawShown=false;
  if(!rawShown){rawShown=true;HmdMatrix44_t p=sys->GetProjectionMatrix(Eye_Left,.1f,100);
   printf("Headset eye tangents (left right top bottom): L %.3f %.3f %.3f %.3f  R %.3f %.3f %.3f %.3f  projection m12 %.3f\n",
    raw[0][0],raw[0][1],raw[0][2],raw[0][3],raw[1][0],raw[1][1],raw[1][2],raw[1][3],p.m[1][2]);}
  // The game draws each eye in half the window below the 8 tag rows, with a whole-degree FOV.
  const double pi=3.14159265358979;
  // HP2 Extended widens every view for screens wider than 4:3 (its "FOV correction"), portals included:
  // it draws tan(FOV/2) * windowAspect/(4/3) across. Measured from head turns: 124 degrees drawn for 108 asked at 16:9.
  // The height follows from the portal's own width/height.
  // Numpad 6/4 = everything bigger and closer / smaller and farther, numpad 8/2 = less / more stretched up and down
  // (5% steps on top of that, saved to HP2VR.ini as FovPct / AspectPct).
  static int hPct=opt("FovPct",100,50,200),vPct=opt("AspectPct",100,25,400);
  static bool pad[4];
  const int padKeys[4]={VK_NUMPAD4,VK_NUMPAD6,VK_NUMPAD2,VK_NUMPAD8};
  for(int k=0;k<4;k++){
   bool down=(GetAsyncKeyState(padKeys[k])&0x8000)!=0;
   if(down&&!pad[k]){
    int step=k&1?5:-5;
    if(k<2)hPct=std::clamp(hPct+step,50,200);else vPct=std::clamp(vPct+step,25,400);
    char v[8];snprintf(v,sizeof(v),"%d",hPct);WritePrivateProfileStringA("HP2VR","FovPct",v,".\\HP2VR.ini");
    snprintf(v,sizeof(v),"%d",vPct);WritePrivateProfileStringA("HP2VR","AspectPct",v,".\\HP2VR.ini");
    printf("View tuning: FovPct=%d AspectPct=%d\n",hPct,vPct);
   }
   pad[k]=down;
  }
  // Sequential eyes: each eye is the whole window on alternate frames (the game reports "seq 1"); otherwise both side by side.
  bool seq=strstr(bridge.info," seq 1")!=nullptr;
  double top=area.bottom>16?8.0/area.bottom:0,eyeAspect=aspect/(seq?1:2)/(1-top)*vPct/100;
  double widen=std::max(1.0,aspect*.75)*hPct/100;
  // Ask for the FOV that, once widened, covers the headset; then crop to what each eye needs.
  // Drawing wider than the lenses (15% overscan) was tried for the black edges when turning: more black and ~110 ms lag.
  int deg=int(ceil(360/pi*atan(fitStereo(raw,eyeAspect,box)/widen)));
  double tg=tan(deg*pi/360)*widen;
  eyeBounds(raw,eyeAspect,tg,box);
  bridge.fov=deg*100;
  bridge.halfIpd=int(1000*fabs(sys->GetEyeToHeadTransform(Eye_Right).m[0][3]));
  bridge.frame(sys,tapped[0],aspect,w);
  bool play=bridge.play;
  static char info[128];
  if(strcmp(info,bridge.info)){strcpy(info,bridge.info);printf("Game canvas: %s (window %dx%d)\n",info,int(area.right),int(area.bottom));}
  if(tapped[1])sbs=!sbs;
  auto t0=std::chrono::steady_clock::now();
  int tag=c.frame(w,bridge,sbs);
  double grabMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t0).count();
  // A window that is loading or resizing can fail one capture; skip the frame instead of quitting.
  static bool failing=false;
  if(tag==-2){if(!failing)puts("Capture failed, retrying. Use windowed mode if this repeats.");failing=true;Sleep(35);continue;}
  failing=false;
  // Keep the last stereo frame through untagged frames (capture timing, a level part loading) for 2 s instead of dropping to 2D.
  ULONGLONG now=GetTickCount64();
  if(tag>=0)lastTag=now;
  // Every 10 s while playing: new game frames per second, the longest wait for one (a hitch), pose-to-capture lag, capture time.
  static ULONGLONG statFrom=now,newAt=now,worst=0;static int fresh=0,loops=0,lastId=-1;static double grabSum=0;
  loops++;grabSum+=grabMs;
  if(tag>=0&&(tag&255)!=lastId){lastId=tag&255;fresh++;worst=std::max(worst,now-newAt);newAt=now;bridge.seen(lastId,now);}
  if(now-statFrom>=10000){
   if(play)printf("Speed: %.0f game frames/s, longest wait %d ms, lag %.0f ms, capture %.1f ms\n",
    fresh*1000.0/(now-statFrom),int(worst),bridge.lag*1000,grabSum/loops);
   statFrom=now;fresh=loops=0;worst=0;grabSum=0;
  }
  if(play&&c.have[0]&&(!seq||c.have[1])&&now-lastTag<2000){
   if(shown){o->HideOverlay(id);shown=false;}
   int err=0;
   for(int e=0;e<2;e++){
    VRTextureWithPose_t t={};t.handle=c.eyes[seq?e:0];t.eType=TextureType_DirectX;t.eColorSpace=ColorSpace_Gamma;
    t.mDeviceToAbsoluteTracking=c.pose[seq?e:0];
    // Left eye in the left half of the frame, right eye in the right half.
    float u0=seq?box[e][0]:.5f*(e+box[e][0]),u1=seq?box[e][2]:.5f*(e+box[e][2]);
    VRTextureBounds_t b={u0,float(top+(1-top)*box[e][1]),u1,float(top+(1-top)*box[e][3])};
    if(int r=VRCompositor()->Submit(EVREye(e),&t,&b,Submit_TextureWithPose))err=r;
   }
   shadeTo(float(bridge.cfg.fade));
   if(err)snprintf(line,sizeof(line),"Mode stereo, SteamVR Submit error %d",err);
   else snprintf(line,sizeof(line),"Mode stereo OK (window %dx%d, game canvas %s)",int(area.right),int(area.bottom),bridge.info);
   report(line);
   continue;
  }
  shadeTo(0);
  if(!shown||tapped[1]||tapped[0]||play!=wasPlay){
   wasPlay=play;
   VRTextureBounds_t bounds={0,0,sbs?.5f:1.f,1};
   // Always a screen fixed in the room: one glued to the head made people sick.
   auto screen=m;float c=cos(bridge.yaw0),s=sin(bridge.yaw0);
   screen.m[0][0]=screen.m[2][2]=c;screen.m[0][2]=-s;screen.m[2][0]=s;
   screen.m[0][3]=bridge.ox+2*s;screen.m[1][3]=bridge.oy;screen.m[2][3]=bridge.oz-2*c;
   o->SetOverlayTransformAbsolute(id,TrackingUniverseStanding,&screen);
   o->SetOverlayWidthInMeters(id,2.3f);
   report(play?"Mode 2D screen: playing, but the game frames have no stereo tag":"Mode 2D screen: menu, cutscene or game paused");
   if(o->SetOverlayTextureBounds(id,&bounds)||
      o->SetOverlayFlag(id,VROverlayFlags_SideBySide_Parallel,false)||
      o->SetOverlayTexelAspect(id,sbs?2.f:1.f)){status=5;break;}
  }
  Texture_t t={c.tex,TextureType_DirectX,ColorSpace_Gamma};
  auto err=o->SetOverlayTexture(id,&t);
  if(err||(!shown && o->ShowOverlay(id))){printf("Overlay error %d\n",int(err));status=7;break;}
  shown=true;
 }
 o->HideOverlay(id);o->ClearOverlayTexture(id);o->DestroyOverlay(id);
 if(shade)o->DestroyOverlay(shade);
 return status;
}
int main(){
 SetProcessDPIAware();setvbuf(stdout,nullptr,_IONBF,0);
 winrt::init_apartment();  // Windows Graphics Capture (wgc.h)
 EVRInitError e=VRInitError_None;IVRSystem* sys=nullptr;
 // Scene: submits per-eye frames; overlays still work for the menu.
 // Retry: right after a previous companion exits SteamVR can refuse the connection for a moment (error 309).
 for(int i=0;i<15;i++){
  sys=VR_Init(&e,VRApplication_Scene);
  if(!e&&sys)break;
  printf("SteamVR: %s, retrying\n",VR_GetVRInitErrorAsEnglishDescription(e));Sleep(1000);
 }
 if(e||!sys){printf("SteamVR: %s\n",VR_GetVRInitErrorAsEnglishDescription(e));return 1;}
 int code=run(sys);printf("Exit %d\n",code);VR_Shutdown();return code;
}
