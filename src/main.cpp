#define NOMINMAX
#define NOMINMAX
#include <winsock2.h>
#include <windows.h>
#include <d3d11.h>
#include <dwmapi.h>
#include <stdio.h>
#include <wchar.h>
#include <algorithm>
#include <math.h>
#include <DirectXPackedVector.h>
#include <chrono>
#include "openvr.h"
#include "vrinput.h"
#include "display.h"
#include "wgc.h"
#include "portalfix.h"
#include "sharedframe.h"
#include "turn.h"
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
 TurnPass turn;
 bool paired=false;
 ID3D11Device* device=nullptr; ID3D11DeviceContext* ctx=nullptr;
 ID3D11Texture2D* tex=nullptr;
 ID3D11Texture2D* eyes[2]={};bool have[2]={};HmdMatrix34_t pose[2]={}; HDC dc=CreateCompatibleDC(nullptr); HBITMAP bmp=nullptr; HGDIOBJ old=nullptr;
 void* bits=nullptr; int width=0,height=0;
 // Windows Graphics Capture instead of BitBlt (~25 ms a frame): only new window images are taken, they stay on the GPU,
 // and only the 88x8 tag is read back. BitBlt stays for untagged frames (the 2D screen's menus are drawn on the CPU).
 WindowCapture wgc; ID3D11Texture2D* stage=nullptr; ULONGLONG retryAt=0; int lastGrab=-1;
 // Tag of the newest window image, its eyes copied when tagged; -1 untagged, -3 capture unusable.
 // Frames shared by hp2vrhook.dll inside the game (no desktop compositor in between); window capture while they are not coming.
 SharedReader shared;ID3D11Texture2D* stage16=nullptr;
 // Eye textures follow the source: BGRA from window capture, linear FP16 from the game's own frames, of the window's size
 // or the full frames' own. part: what of the game's wide picture each holds {left,top,right,bottom}.
 DXGI_FORMAT eyeFormat=DXGI_FORMAT_B8G8R8A8_UNORM;UINT eyeW=0,eyeH=0;
 float part[2][4]={{0,0,1,1},{0,0,1,1}};
 void wholePart(){for(auto& p:part){p[0]=p[1]=0;p[2]=p[3]=1;}}
 bool eyesAs(DXGI_FORMAT f,UINT w,UINT h){
  if(f==eyeFormat&&w==eyeW&&h==eyeH&&eyes[0])return true;
  turn.reset();paired=false;eyeW=w;eyeH=h;
  D3D11_TEXTURE2D_DESC d={};d.Width=w;d.Height=h;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
  d.Format=f;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
  for(int e=0;e<2;e++){if(eyes[e])eyes[e]->Release();eyes[e]=nullptr;have[e]=false;}
  eyeFormat=f;
  return SUCCEEDED(device->CreateTexture2D(&d,nullptr,&eyes[0]))&&SUCCEEDED(device->CreateTexture2D(&d,nullptr,&eyes[1]));
 }
 int grab(HWND w,POINT at,Bridge& bridge){
  ID3D11Texture2D* screen=shared.next(device,ctx,w);
  int x=0,y=0;
  static int said=-1;
  if(shared.live()){
   if(said!=2){said=2;puts("Capture: shared frames from the game");}
   if(wgc.window)wgc.stop();
   if(!screen)return lastGrab;
  }else{
   if(wgc.window!=w){
    if(GetTickCount64()<retryAt)return -3;
    retryAt=GetTickCount64()+2000;
    int ok=wgc.start(device,w);
    if(said!=ok){said=ok;puts(ok?"Capture: Windows Graphics Capture":"Capture: Windows Graphics Capture unavailable, using BitBlt");}
    if(!ok)return -3;
   }
   screen=wgc.next();
   if(!screen)return wgc.window?lastGrab:-3;
   // The image covers the window's visible frame; the game draws in its client area.
   RECT fb={};DwmGetWindowAttribute(w,DWMWA_EXTENDED_FRAME_BOUNDS,&fb,sizeof(fb));
   x=at.x-fb.left;y=at.y-fb.top;
  }
  D3D11_TEXTURE2D_DESC sd;screen->GetDesc(&sd);
  const EyePictures& pair=shared.made;
  if(shared.live()&&shared.eyes==2&&shared.tag>=0&&2*pair.w<=sd.Width&&pair.h<=sd.Height){
   // Full frames: the left eye's picture and right of it the right eye's, drawn for the frame id the hook
   // passed along (no tag in the picture: the game's HUD is drawn over the middle of it).
   if(!eyesAs(sd.Format,pair.w,pair.h))return lastGrab=-1;
   for(int e=0;e<2;e++){
    D3D11_BOX one={e*pair.w,0,0,(e+1)*pair.w,pair.h,1};
    ctx->CopySubresourceRegion(eyes[e],0,0,0,0,screen,0,&one);have[e]=true;pose[e]=bridge.sent[shared.tag&255];
   }
   memcpy(part,pair.box,sizeof(part));
   paired=true;return lastGrab=shared.tag&255;
  }
  if(x<0||y<0||x+width>int(sd.Width)||y+height>int(sd.Height))return lastGrab=-1;
  bool half=sd.Format==DXGI_FORMAT_R16G16B16A16_FLOAT;
  ID3D11Texture2D*& st=half?stage16:stage;
  if(!st){
   D3D11_TEXTURE2D_DESC d={};d.Width=88;d.Height=8;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
   d.Format=sd.Format;d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
   if(FAILED(device->CreateTexture2D(&d,nullptr,&st)))return -3;
  }
  D3D11_BOX b={UINT(x),UINT(y),0,UINT(x+88),UINT(y+8),1};
  ctx->CopySubresourceRegion(st,0,0,0,0,screen,0,&b);
  int tag=-1;D3D11_MAPPED_SUBRESOURCE m;
  if(SUCCEEDED(ctx->Map(st,0,D3D11_MAP_READ,0,&m))){
   if(half){
    // Linear FP16: the tag's white and black blocks are 1.0 and 0.0; readTag only looks at green.
    unsigned px[88*8];
    for(int r=0;r<8;r++)for(int i=0;i<88;i++){
     float g=DirectX::PackedVector::XMConvertHalfToFloat(((unsigned short*)((char*)m.pData+r*m.RowPitch))[i*4+1]);
     // Back to display gamma, so the tag reads through fades exactly as from a window capture.
     px[r*88+i]=unsigned(powf(std::clamp(g,0.f,1.f),1/2.2f)*255+.5f)<<8;
    }
    tag=readTag(px,88,8);
   }else tag=readTag((unsigned*)m.pData,int(m.RowPitch/4),8);
   ctx->Unmap(st,0);
  }
  if(tag>=0){
   if(!eyesAs(sd.Format,width,height))return lastGrab=-1;
   paired=false;wholePart();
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
  // The eyes' copies are short work with a deadline: ahead of the game's long frames in the graphics card's queue.
  IDXGIDevice* priority=nullptr;if(SUCCEEDED(hr)&&SUCCEEDED(device->QueryInterface(__uuidof(IDXGIDevice),(void**)&priority))){
   if(FAILED(priority->SetGPUThreadPriority(7)))puts("Graphics card priority refused");priority->Release();}
  return dc && SUCCEEDED(hr);
 }
 void clear(){
  turn.reset();paired=false;
  if(tex){tex->Release();tex=nullptr;}
  for(int e=0;e<2;e++){if(eyes[e])eyes[e]->Release();eyes[e]=nullptr;have[e]=false;}
  if(stage){stage->Release();stage=nullptr;}
  if(stage16){stage16->Release();stage16=nullptr;}
  eyeFormat=DXGI_FORMAT_B8G8R8A8_UNORM;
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
   if(FAILED(device->CreateTexture2D(&d,nullptr,&tex)))return -2;
  }
  POINT at={0,0};ClientToScreen(w,&at);
  if(!bridge.launcher){int tag=grab(w,at,bridge);if(tag>=0)return tag;}
  lastGrab=-1;
  // Copy from the screen, not the window DC: a DX11 window's DC only holds its last GDI image (the launcher).
  HDC src=GetDC(nullptr);
  if(!src)return -2;
  BOOL ok=BitBlt(dc,0,0,width,height,src,at.x,at.y,SRCCOPY);
  ReleaseDC(nullptr,src);if(!ok)return -2;
  if(bridge.launcher)bridge.front.blit(dc);
  GdiFlush();
  auto pixels=(unsigned*)bits;
  int tag=bridge.launcher?-1:readTag(pixels,width,height);
  renderUI(dc,pixels,width,height,bridge,stereo&&tag<0);
  // A tagged frame holds both eyes side by side; keep it apart from the overlay texture.
  int e=tag>=0?(tag>>8)&1:0;
  if(tag>=0&&!eyesAs(DXGI_FORMAT_B8G8R8A8_UNORM,width,height))return -2;
  ctx->UpdateSubresource(tag>=0?eyes[e]:tex,0,nullptr,bits,width*4,0);ctx->Flush();
  if(tag>=0){paired=false;wholePart();have[e]=true;pose[e]=bridge.sent[tag&255];}
  return tag;
 }
};
static int run(IVRSystem* sys){
 auto o=VROverlay();VROverlayHandle_t id=0;
 if(!o||o->CreateOverlay("hp2vr.tr.view","HP2 VR",&id)){puts("Overlay unavailable. Close other HP2VR sessions.");return 2;}
 Capture c;
 if(!c.init(sys)){puts("D3D11 device unavailable.");return 3;}
 if(!c.turn.init(c.device))puts("Turn correction unavailable: using normal SteamVR submission");
 VRCompositor()->SetTrackingSpace(TrackingUniverseStanding);
 // Motion vignette: a head-locked dark ring 1 m ahead, faded in with the comfort setting while stereo frames show.
 VROverlayHandle_t shade=0;bool shading=false;
 if(!o->CreateOverlay("hp2vr.tr.vignette","HP2 VR vignette",&shade)){
  static unsigned char ring[128*128*4];vignette(ring,128);o->SetOverlayRaw(shade,ring,128,128,4);
  HmdMatrix34_t v={};v.m[0][0]=v.m[1][1]=v.m[2][2]=1;v.m[2][3]=-1;
  o->SetOverlayTransformTrackedDeviceRelative(shade,k_unTrackedDeviceIndex_Hmd,&v);o->SetOverlayWidthInMeters(shade,3.2f);
 }
 // Vendor menu (display.h drawHud): head-locked 2 m ahead, 2 m wide, shown with stereo frames while a vendor's offer is open.
 // The game's own HUD is drawn into the eyes by the game (full frames shrink its canvas to the middle of the view).
 VROverlayHandle_t hud=0;bool hudShown=false;HudState hudDrawn;ULONGLONG hudAt=0;
 const int hudW=500,hudH=int(hudW*hudV/hudU);static unsigned char hudPx[500*350*4];
 if(!o->CreateOverlay("hp2vr.tr.hud","HP2 VR HUD",&hud)){
  HmdMatrix34_t v={};v.m[0][0]=v.m[1][1]=v.m[2][2]=1;v.m[2][3]=-2;
  o->SetOverlayTransformTrackedDeviceRelative(hud,k_unTrackedDeviceIndex_Hmd,&v);o->SetOverlayWidthInMeters(hud,float(4*hudU));
  o->SetOverlaySortOrder(hud,1);
 }
 // Wand cursor on the vendor menu: a 3 cm gold dot where the wand's ray meets it (VRLink.Vendor's WandU/WandT).
 VROverlayHandle_t cursor=0;bool cursorShown=false;
 if(!o->CreateOverlay("hp2vr.tr.cursor","HP2 VR wand cursor",&cursor)){
  static unsigned char dot[32*32*4];
  for(int y=0;y<32;y++)for(int x=0;x<32;x++){
   double r=hypot(x-15.5,y-15.5);unsigned char* p=dot+4*(y*32+x);
   p[0]=255;p[1]=r<9?240:210;p[2]=r<9?200:121;p[3]=r<15?(r<12?255:160):0;  // light centre, gold rim
  }
  o->SetOverlayRaw(cursor,dot,32,32,4);o->SetOverlayWidthInMeters(cursor,.03f);o->SetOverlaySortOrder(cursor,2);
 }else cursor=0;
 auto hudTo=[&](bool show,const HudState& s){
  if(!hud)return;
  show=show&&s.vendor;
  // Redrawn only when the lit answer changes (see drawHud).
  if(show&&(!hudShown||s.vendor!=hudDrawn.vendor||s.pick!=hudDrawn.pick)&&GetTickCount64()-hudAt>=30){
   hudAt=GetTickCount64();hudDrawn=s;drawHud(s,hudPx,hudW,hudH);o->SetOverlayRaw(hud,hudPx,hudW,hudH,4);
  }
  if(show!=hudShown){hudShown=show;if(show)o->ShowOverlay(hud);else o->HideOverlay(hud);}
  // The wand's aim on the menu: only the dot's place changes (no texture upload), so the menu does not flicker.
  bool aim=show&&cursor&&abs(s.u)<1000&&abs(s.t)<1000;
  if(aim){HmdMatrix34_t v={};v.m[0][0]=v.m[1][1]=v.m[2][2]=1;v.m[0][3]=2*s.u/1000.f;v.m[1][3]=2*s.t/1000.f;v.m[2][3]=-1.98f;
   o->SetOverlayTransformTrackedDeviceRelative(cursor,k_unTrackedDeviceIndex_Hmd,&v);}
  if(aim!=cursorShown){cursorShown=aim;if(aim)o->ShowOverlay(cursor);else o->HideOverlay(cursor);}
 };
 auto shadeTo=[&](float f){
  if(!shade)return;
  if((f>.005f)!=shading){shading=f>.005f;if(shading)o->ShowOverlay(shade);else o->HideOverlay(shade);}
  if(shading)o->SetOverlayAlpha(shade,f);
 };
 HmdMatrix34_t m={};m.m[0][0]=m.m[1][1]=m.m[2][2]=1;m.m[2][3]=-1.5f;
 if(o->SetOverlayTransformTrackedDeviceRelative(id,k_unTrackedDeviceIndex_Hmd,&m)||
    o->SetOverlayWidthInMeters(id,opt("WidthCm",270,100,450)/100.f))return 4;
 Bridge bridge;ID3D11Texture2D* black=nullptr;
 puts(bridge.actions.init());
 bridge.cfg.turn=opt("Turn",1,0,4);bridge.cfg.walk=opt("Walk",2,0,4);bridge.cfg.shade=opt("Vignette",2,0,3);
 bridge.cfg.height=opt("HeightCm",150,120,200);bridge.cfg.sitting=opt("Sitting",0,0,1);
 bridge.portalScale=opt("PortalScale",1000,100,4000);
 bridge.debugMarks=opt("DebugMarks",0,0,4);
 // Full frames (FullFrames=1, the default): hp2vrhook.dll makes the game draw both eyes in one pass.
 // Without the hook's engine hooks it falls back to Sequential (1: alternate frames) or side-by-side portals (0).
 const int sequentialSetting=opt("Sequential",0,0,1);const bool fullSetting=opt("FullFrames",1,0,1)!=0;
 // Pixels of each eye's picture in full frames, as the height of a 16:9 window. 1080 gives the lens 2.3 times the pixels of
 // 0.1 (nothing is drawn beside it any more) and held 72 frames a second in the entrance hall on an RTX 3060 laptop, where
 // 1440 fell to 45 once SteamVR had shown a menu (it then renders at the headset's full rate and leaves the game less).
 const int pictureHeight=opt("PictureHeight",1080,720,2160);const double eyePixels=pictureHeight*pictureHeight*16/9.;
 // shortcut: hand fit read from HP2VR.ini for tuning; hard-code it once the hands look right.
 const char* handKeys[8]={"HandPitch","HandYaw","HandRoll","HandMirror","GripX","GripY","GripZ","WandTilt"};
 for(int i=0;i<8;i++)bridge.handFix[i]=opt(handKeys[i],bridge.handFix[i],i==3?0:-65536,i==3?2:65536);
 bool wasPlay=false,wasLauncher=false;
 bool sbs=opt("Stereo",0,0,1),shown=false;
 bool keys[3]={};HWND last=nullptr;bool active=false;
 puts("Focus Game.exe. F8 recenter | F9 stereo | F10 exit");
 int status=0;
 // Status lines for HP2VR.log, printed only when they change.
 auto report=[](const char* s){static char prev[300];if(strcmp(prev,s)){strncpy(prev,s,sizeof(prev)-1);puts(s);}};
 char line[300];ULONGLONG lastTag=0;
 for(;;){
  TrackedDevicePose_t renderHead={};
  if(bridge.play||bridge.cine){
   auto err=VRCompositor()->WaitGetPoses(&renderHead,1,nullptr,0);
   if(err){snprintf(line,sizeof(line),"SteamVR WaitGetPoses error %d",int(err));report(line);}
  }else Sleep(10);
  VREvent_t event;
  while(sys->PollNextEvent(&event,sizeof(event)))if(event.eventType==VREvent_Quit){sys->AcknowledgeQuit_Exiting();return 0;}
  HWND w=GetForegroundWindow();
  // The game it served has exited (Quit from the game's menu, or a crash): HP2VR.exe ends with it.
  static HANDLE gameProc=nullptr;
  if(gameProc&&WaitForSingleObject(gameProc,0)==WAIT_OBJECT_0){puts("The game has closed: HP2VR exits");break;}
  if(last!=w){last=w;active=game(w);bridge.idle();
   static DWORD fixed=0;DWORD pid=0;GetWindowThreadProcessId(w,&pid);
   if(active&&pid!=fixed){fixed=pid;puts(portalfix::apply(pid));c.shared.reset();puts(loadHook(pid));
    if(gameProc)CloseHandle(gameProc);gameProc=OpenProcess(SYNCHRONIZE,FALSE,pid);}}
  bool tapped[3];
  for(int k=0;k<3;k++){bool now=(GetAsyncKeyState(VK_F8+k)&0x8000)!=0;tapped[k]=now&&!keys[k];keys[k]=now;}
  if(tapped[2])break;
  if(!active||IsIconic(w)){
   if(bridge.front.parent)bridge.front.detach();
   char title[120]="";GetWindowTextA(w,title,sizeof(title));
   snprintf(line,sizeof(line),"VR paused: the game window is not in front (front: \"%s\")",title);report(line);
   if(shown)o->HideOverlay(id);
   shadeTo(0);hudTo(false,bridge.hud);shown=false;bridge.idle();Sleep(35);continue;
  }
  RECT area={};GetClientRect(w,&area);
  double aspect=area.bottom?double(area.right)/area.bottom:1.33;
  float raw[2][4],box[2][4];
  for(int e=0;e<2;e++)sys->GetProjectionRaw(EVREye(e),&raw[e][0],&raw[e][1],&raw[e][2],&raw[e][3]);
  static bool rawShown=false;
  if(!rawShown){rawShown=true;HmdMatrix44_t p=sys->GetProjectionMatrix(Eye_Left,.1f,100);
   printf("Headset eye tangents (left right top bottom): L %.3f %.3f %.3f %.3f  R %.3f %.3f %.3f %.3f  projection m12 %.3f\n",
    raw[0][0],raw[0][1],raw[0][2],raw[0][3],raw[1][0],raw[1][1],raw[1][2],raw[1][3],p.m[1][2]);}
  // The game draws with a whole-degree FOV: each eye in the whole window, or in half of it below the 8 tag rows (portals).
  const double pi=3.14159265358979;
  // HP2 Extended widens every view for screens wider than 4:3 (its "FOV correction"), portals included:
  // it draws tan(FOV/2) * windowAspect/(4/3) across. Measured from head turns: 124 degrees drawn for 108 asked at 16:9.
  // The height follows from the portal's own width/height.
  bool full=fullSetting&&c.shared.fullFrames();
  bridge.sequential=full?2:sequentialSetting;
  {static int said=-1;int now=full?1:c.shared.live()&&c.shared.hdr->pairFail?2:0;
   if(now!=said&&c.shared.live()){said=now;
    puts(now==1?"Full frames: the game draws both eyes in one pass":now==2?"Full frames: the right eye stopped reaching the screen, using portals":
     fullSetting?"Full frames unavailable (engine hooks missing), using portals":"Full frames off (FullFrames=0)");}}
  // Each eye is the whole window: full frames ("seq 2", both eyes in one shared frame) and sequential eyes ("seq 1",
  // alternate frames); otherwise both eyes side by side in one frame.
  bool seq=strstr(bridge.info," seq 1")!=nullptr||strstr(bridge.info," seq 2")!=nullptr;
  double top=!seq&&area.bottom>16?8.0/area.bottom:0,eyeAspect=aspect/(seq?1:2)/(1-top);
  double widen=std::max(1.0,aspect*.75);
  // Ask for the FOV that, once widened, covers the headset; then crop to what each eye needs.
  // Drawing wider than the lenses (15% overscan) was tried for the black edges when turning: more black and ~110 ms lag.
  int deg=int(ceil(360/pi*atan(fitStereo(raw,eyeAspect,box)/widen)));
  double tg=tan(deg*pi/360)*widen;
  eyeBounds(raw,eyeAspect,tg,box);
  // Full frames: the game keeps the wide view (it culls with it), but only what the lenses show is drawn into the eyes.
  if(full&&seq&&c.shared.hdr){
   EyePictures ask=eyePictures(raw,tg,box,aspect,eyePixels);
   if(memcmp(&ask,&c.shared.hdr->ask,sizeof(ask))){
    c.shared.hdr->ask=ask;const float* b=ask.box[0];
    printf("Eye pictures: %ux%u each, of the game's %dx%d view; the lens shows %.0fx%.0f of them\n",ask.w,ask.h,
     int(area.right),int(area.bottom),(box[0][2]-box[0][0])/(b[2]-b[0])*ask.w,(box[0][3]-box[0][1])/(b[3]-b[1])*ask.h);
   }
  }
  bridge.fov=deg*100;
  bridge.halfIpd=int(1000*fabs(sys->GetEyeToHeadTransform(Eye_Right).m[0][3]));
  bridge.frame(sys,tapped[0],aspect,w);
  if(c.shared.hdr)c.shared.hdr->sent=bridge.frameId;
  bool play=bridge.play;
  static char info[128];
  if(strcmp(info,bridge.info)){strcpy(info,bridge.info);printf("Game canvas: %s (window %dx%d)\n",info,int(area.right),int(area.bottom));}
  if(tapped[1])sbs=!sbs;
  auto t0=std::chrono::steady_clock::now();
  bool crop=sbs&&!bridge.launcher;
  int tag=c.frame(w,bridge,crop);
  double grabMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t0).count();
  // A window that is loading or resizing can fail one capture; skip the frame instead of quitting.
  static bool failing=false;
  if(tag==-2){if(!failing)puts("Capture failed, retrying. Use windowed mode if this repeats.");failing=true;Sleep(35);continue;}
  failing=false;
  // Keep the last stereo frame through untagged frames (capture timing, a level part loading) for 2 s instead of dropping to 2D.
  ULONGLONG now=GetTickCount64();
  if(tag>=0)lastTag=now;
  // Every 10 s while playing: new game frames per second, the longest wait for one (a hitch), pose-to-capture lag, capture time.
  static ULONGLONG statFrom=now,newAt=now,worst=0;static int fresh=0,loops=0,lastId=-1;static double grabSum=0,widest=0;
  loops++;grabSum+=grabMs;
  if(tag>=0&&(tag&255)!=lastId){lastId=tag&255;fresh++;worst=std::max(worst,now-newAt);newAt=now;bridge.seen(lastId,now);}
  if(now-statFrom>=10000){
   if(play)printf("Speed: %.0f game frames/s, longest wait %d ms, lag %.0f ms, capture %.1f ms, eyes %ux%u, turn %.1f degrees\n",
    fresh*1000.0/(now-statFrom),int(worst),bridge.lag*1000,grabSum/loops,c.eyeW,c.eyeH,widest*180/pi);
   statFrom=now;fresh=loops=0;worst=0;grabSum=widest=0;
  }
  if(play&&c.have[0]&&(!seq||c.have[1])&&now-lastTag<2000){
   if(shown){o->HideOverlay(id);shown=false;}
   bool pair=seq&&c.paired;
   double yaw=pair&&full&&renderHead.bPoseIsValid?
    turnAngle(c.pose[0],renderHead.mDeviceToAbsoluteTracking,tg,raw,c.part):0;
   widest=std::max(widest,fabs(yaw));
   float uv[2][4];lensBounds(top,box,c.part,uv);
   bool prepared=pair&&c.turn.draw(c.device,c.ctx,c.eyes,yaw,tg,c.part,uv);
   // Flush the final two eyes together, after the warp or identity copy.
   if(c.paired)c.ctx->Flush();
   if(prepared){static bool said=false;if(!said){puts("Turn correction: stable stereo targets with spare image margins");said=true;}}
   int err=0;
   for(int e=0;e<2;e++){
    VRTextureWithPose_t t={};t.handle=c.eyes[seq?e:0];t.eType=TextureType_DirectX;
    t.eColorSpace=c.eyeFormat==DXGI_FORMAT_R16G16B16A16_FLOAT?ColorSpace_Linear:ColorSpace_Gamma;  // the game's own frames are linear FP16
    t.mDeviceToAbsoluteTracking=c.pose[seq?e:0];
    if(prepared){t.handle=c.turn.target[e].Get();if(yaw!=0)t.mDeviceToAbsoluteTracking=turnPose(c.pose[e],yaw);}
    // Left eye in the left half of the frame, right eye in the right half.
    float u0=seq?uv[e][0]:.5f*(e+uv[e][0]),u1=seq?uv[e][2]:.5f*(e+uv[e][2]);
    VRTextureBounds_t b={u0,uv[e][1],u1,uv[e][3]};
    if(int r=VRCompositor()->Submit(EVREye(e),&t,&b,Submit_TextureWithPose))err=r;
   }
   shadeTo(float(bridge.cfg.fade));hudTo(true,bridge.hud);
   if(err)snprintf(line,sizeof(line),"Mode stereo, SteamVR Submit error %d",err);
   else snprintf(line,sizeof(line),"Mode stereo OK (window %dx%d, game canvas %s)",int(area.right),int(area.bottom),bridge.info);
   report(line);
   continue;
  }
  shadeTo(0);hudTo(false,bridge.hud);
  if(!shown||tapped[1]||tapped[0]||play!=wasPlay||bridge.launcher!=wasLauncher){
   wasLauncher=bridge.launcher;
   wasPlay=play;
   VRTextureBounds_t bounds={0,0,crop?.5f:1.f,1};
   // Always a screen fixed in the room: one glued to the head made people sick.
   auto screen=m;float c=cos(bridge.yaw0),s=sin(bridge.yaw0);
   screen.m[0][0]=screen.m[2][2]=c;screen.m[0][2]=-s;screen.m[2][0]=s;
   screen.m[0][3]=bridge.ox+2*s;screen.m[1][3]=bridge.oy;screen.m[2][3]=bridge.oz-2*c;
   o->SetOverlayTransformAbsolute(id,TrackingUniverseStanding,&screen);
   o->SetOverlayWidthInMeters(id,2.3f);
   report(bridge.launcher?"Launcher: VR pointers enabled":play?"Mode 2D screen: playing, but the game frames have no stereo tag":bridge.cine?"Mode 2D screen: story cinematic, dark around it":"Mode 2D screen: menu, cutscene or game paused");
   if(o->SetOverlayTextureBounds(id,&bounds)||
      o->SetOverlayFlag(id,VROverlayFlags_SideBySide_Parallel,false)||
      o->SetOverlayTexelAspect(id,crop?2.f:1.f)){status=5;break;}
  }
  // Story cinematics (the game replies "C"): the 2D screen with nothing around it, by submitting black eyes.
  if(bridge.cine){
   if(!black){D3D11_TEXTURE2D_DESC d={};d.Width=d.Height=8;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
    d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;static unsigned zero[64];
    for(auto& z:zero)z=0xff000000u;D3D11_SUBRESOURCE_DATA s={zero,32,0};c.device->CreateTexture2D(&d,&s,&black);}
   Texture_t dark={black,TextureType_DirectX,ColorSpace_Gamma};
   for(int e=0;e<2&&black;e++)VRCompositor()->Submit(EVREye(e),&dark);
  }
  Texture_t t={c.tex,TextureType_DirectX,ColorSpace_Gamma};
  auto err=o->SetOverlayTexture(id,&t);
  if(err||(!shown && o->ShowOverlay(id))){printf("Overlay error %d\n",int(err));status=7;break;}
  shown=true;
 }
 if(black)black->Release();
 o->HideOverlay(id);o->ClearOverlayTexture(id);o->DestroyOverlay(id);
 if(shade)o->DestroyOverlay(shade);
 if(hud)o->DestroyOverlay(hud);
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
