#include "controls.h"
#include "actions.h"
#include "launcher.h"
using namespace vr;
// This window exists before Unreal starts. Keep clicks in its client area,
// including its own child controls, and out of all other applications.
inline bool isLauncher(HWND w){
 wchar_t cls[256]={};
 int n=GetClassNameW(w,cls,256);
 constexpr wchar_t suffix[]=L"M212FrontEnd";
 constexpr int len=int(sizeof(suffix)/sizeof(wchar_t))-1;
 return n>=len&&!_wcsicmp(cls+n-len,suffix);
}
// M212ManualButton polls the current mouse state about every 20 ms.
// Give it separate hover, pressed and released samples without blocking VR.
struct LauncherClick {
 HWND target=nullptr;
 POINT at={};
 ULONGLONG since=0;
 bool down=false;
 static bool mouse(DWORD flag){
  INPUT event={};event.type=INPUT_MOUSE;event.mi.dwFlags=flag;
  return SendInput(1,&event,sizeof(event))==1;
 }
 void cancel(){
  // Release only our own press, even when the launcher has already closed.
  if(down&&!mouse(MOUSEEVENTF_LEFTUP))return;
  down=false;target=nullptr;
 }
 bool onTarget()const{
  POINT cursor={};
  return target&&GetForegroundWindow()==target&&isLauncher(target)&&GetCursorPos(&cursor)&&
   cursor.x==at.x&&cursor.y==at.y&&GetAncestor(WindowFromPoint(cursor),GA_ROOT)==target;
 }
 bool begin(HWND w,Ray p,ULONGLONG now){
  RECT r={};
  if(target||!p.valid()||!isLauncher(w)||GetForegroundWindow()!=w||(GetAsyncKeyState(VK_LBUTTON)&0x8000)||
     !GetClientRect(w,&r)||r.right<1||r.bottom<1)return false;
  at={LONG(p.x*(r.right-1)+.5),LONG(p.y*(r.bottom-1)+.5)};
  if(!ClientToScreen(w,&at)||GetAncestor(WindowFromPoint(at),GA_ROOT)!=w||!SetCursorPos(at.x,at.y))return false;
  target=w;since=now;
  if(!onTarget()){cancel();return false;}
  return true;
 }
 void update(HWND w,bool focused,ULONGLONG now){
  if(!target)return;
  if(!focused||target!=w||!onTarget()){cancel();return;}
  if(down){if(now-since>=85)cancel();return;}
  if(now-since<40)return;
  if(now-since>300||(GetAsyncKeyState(VK_LBUTTON)&0x8000)||!mouse(MOUSEEVENTF_LEFTDOWN)){cancel();return;}
  down=true;since=now;
  puts("Launcher: trigger mouse down");
 }
};
inline bool escapeTap(HWND w){
 if(GetForegroundWindow()!=w||isLauncher(w))return false;
 INPUT esc[2]={};
 for(auto& e:esc){e.type=INPUT_KEYBOARD;e.ki.wVk=VK_ESCAPE;e.ki.wScan=MapVirtualKeyA(VK_ESCAPE,MAPVK_VK_TO_VSC);}
 esc[1].ki.dwFlags=KEYEVENTF_KEYUP;
 UINT sent=SendInput(2,esc,sizeof(INPUT));
 if(sent==1)SendInput(1,esc+1,sizeof(INPUT));
 return sent==2;
}
struct Bridge {
 bool launcher=false;
 PressEdge pauseKey,frontTap[2];
 PotionPress potionKey;
 LauncherClick frontClick;
 LauncherPanel front;
 SOCKET sock=INVALID_SOCKET;
 ULONGLONG last=0;bool play=false,cal=false;
 double yaw0=0,ox=0,oy=0,oz=0;
 int serial=0;
 // Stereo: eye the game renders next, half IPD (mm), game FOV*100, and the HMD pose sent with each frame id.
 int eye=0,halfIpd=32,fov=0,frameId=0;HmdMatrix34_t sent[256]={};ULONGLONG sentAt=0;
 // lag: seconds from sending a pose to capturing the frame drawn with it (averaged). Poses are predicted that far ahead
 // (plus the compositor's own ~25 ms), so SteamVR's reprojection has little to turn and shows no black edges.
 double lag=.05;ULONGLONG sentTick[256]={};int seenId=-1;
 void seen(int id,ULONGLONG now){if(id==seenId)return;seenId=id;double s=(now-sentTick[id])*.001;if(s>=0&&s<.5)lag+=(s-lag)*.1;}
 // portalScale: per-eye portal width in 1/1000 of half the game canvas. info: the canvas size the game reports back.
 int portalScale=1000,debugMarks=0,sequential=0;char info[128]="";
 // Hand mesh: turn into the controller frame (pitch, yaw, roll; 16384 = 90 degrees), mesh axis mirrored for the left hand,
 // fist centre in mesh units*10 (X, Y, Z) and the wand's pitch against the forearm. See VRLink.uc.
 int handFix[8]={0,-16384,0,0,17,12,111,-8192};
 Comfort cfg;Menu ui;HudState hud;bool mainMenu=false,menu=false;
 // Spell lesson arrows from the right stick: a count (the game acts when it changes) and the last direction (StickArrow).
 StickArrow arrow;int arrows=0,arrowDir=0;
 // The game is in a story cinematic (reply "C"): HP2VR.exe shows the 2D screen in the dark.
 bool cine=false;
 Actions actions;
 int heldKeys=0;ULONGLONG prev=0;
 void keys(int next){
  // Bits 0-3: W S A D. Bit 4: left mouse button, the game's AltFire (hold to aim a spell, release to cast).
  // Bit 5: Q only drinks a potion. Space also cycles the duel spell.
  for(int j=0;j<6;j++)if((heldKeys^next)&(1<<j)){
   INPUT in={};bool down=next&(1<<j);
   if(j==4){in.type=INPUT_MOUSE;in.mi.dwFlags=down?MOUSEEVENTF_LEFTDOWN:MOUSEEVENTF_LEFTUP;}
   else{in.type=INPUT_KEYBOARD;in.ki.wVk=j==5?'Q':"WSAD"[j];in.ki.wScan=MapVirtualKeyA(in.ki.wVk,MAPVK_VK_TO_VSC);
    in.ki.dwFlags=down?0:KEYEVENTF_KEYUP;}
   if(SendInput(1,&in,sizeof(in)))heldKeys^=1<<j;
  }
 }
 void idle(){
  frontClick.cancel();
  pauseKey={};potionKey={};frontTap[0]={};frontTap[1]={};
  keys(0);cal=false;play=menu=mainMenu=ui.open=cine=false;last=0;
  cfg.update(false,0,0,0,false,0);
 }
 void save(){
  VRPreferences::read(cfg).save();
 }
 Bridge(){
  WSADATA data;
  if(WSAStartup(MAKEWORD(2,2),&data))return;
  sock=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
  sockaddr_in a={};a.sin_family=AF_INET;a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
  // Fixed source port: the game's UdpLink crashed when a restarted companion talked from a new port.
  a.sin_port=htons(27943);
  if(bind(sock,(sockaddr*)&a,sizeof(a)))puts("UDP port 27943 busy. Close other HP2VR.exe copies.");
  a.sin_port=htons(27942);
  connect(sock,(sockaddr*)&a,sizeof(a));u_long nonblock=1;ioctlsocket(sock,FIONBIO,&nonblock);
 }
 // Keep the socket open until the game's last replies arrive: a reply to a closed port crashes the game's UdpLink.
 ~Bridge(){frontClick.cancel();keys(0);Sleep(300);closesocket(sock);WSACleanup();}
 void frame(IVRSystem* sys,bool reset,double aspect,HWND window){
  launcher=isLauncher(window);
  if(launcher||front.parent)front.sync(launcher?window:nullptr,cfg);
  ULONGLONG now=GetTickCount64();char buf[512];int len;
  bool replied=false;
  while((len=recv(sock,buf,sizeof(buf)-1,0))>0){
   last=now;play=buf[0]=='1';mainMenu=buf[0]=='M';menu=mainMenu||buf[0]=='U';cine=buf[0]=='C';
   buf[len]=0;
   // Replies end in " #<frame id>": only the answer to the latest packet frees the next (a reply without one, too).
   if(char* id=strstr(buf," #")){*id=0;len=int(id-buf);if(atoi(id+2)==frameId)replied=true;}else replied=true;
   if(!play||len<=2||!hud.parse(buf+2))hud=HudState{};
   if(play&&len>2){len=int(strlen(buf));int n=len-2<int(sizeof(info))-1?len-2:int(sizeof(info))-1;memcpy(info,buf+2,n);info[n]=0;}
  }
  // A playing game that goes quiet is most likely loading part of the level: hold VR for 2 s instead of 0.3 s.
  if(now-last>(play?2000u:300u))play=menu=mainMenu=cine=false;
  if(!mainMenu)ui.open=false;
  // shortcut: logs the game's state while the start-menu pointer is being sorted out; drop once it works.
  {static int was=-1;int st=play?1:cine?2:mainMenu?3:menu?4:0;const char* names[]={"no reply","playing","story cinematic","main menu","menu"};
   if(st!=was){was=st;printf("Game state: %s\n",names[st]);}}
  double dt=(now-prev)*.001;prev=now;
  if(launcher)play=cine=mainMenu=menu=ui.open=false;
  double lx=0,ly=0,rx=0,ry=0;bool jump=false,stickClick=false,triggers[2]={},xButton=false,pause=false;
  bool triggerValid[2]={},pauseValid=false;
  bool potion=false,potionValid=false;
  TrackedDevicePose_t poses[k_unMaxTrackedDeviceCount]={};
  sys->GetDeviceToAbsoluteTrackingPose(TrackingUniverseStanding,float(play?(lag+.025<.1?lag+.025:.1):0),poses,k_unMaxTrackedDeviceCount);
  if(!poses[0].bPoseIsValid){idle();if(launcher)front.hover(nullptr);return;}
  auto &a=poses[0].mDeviceToAbsoluteTracking.m;
  double yaw=atan2(-a[0][2],a[2][2]);
  if(!cal||reset){yaw0=yaw;ox=a[0][3];oy=a[1][3];oz=a[2][3];cal=true;}
  double c=cos(yaw0),s=sin(yaw0),k=32768/3.14159265;
  int val[18]={};
  auto fill=[&](int i,const HmdMatrix34_t &m){
   auto &p=m.m;
   double x=p[0][3]-ox,z=p[2][3]-oz;
   val[i]=int(1000*(x*s-z*c));val[i+1]=int(1000*(x*c+z*s));val[i+2]=int(1000*(p[1][3]-oy));
   val[i+3]=int(k*atan2(-p[1][2],hypot(p[0][2],p[2][2])));
   val[i+4]=int(k*(atan2(-p[0][2],p[2][2])-yaw0));val[i+5]=int(k*atan2(-p[1][0],p[1][1]));
  };
  fill(0,poses[0].mDeviceToAbsoluteTracking);
  int flags=0;
  for(int j=0;j<2;j++){
   ui.pointer[j]=Ray{};
   auto id=sys->GetTrackedDeviceIndexForControllerRole(j?TrackedControllerRole_RightHand:TrackedControllerRole_LeftHand);
   if(id>=k_unMaxTrackedDeviceCount||!poses[id].bPoseIsValid)continue;
   auto &m=poses[id].mDeviceToAbsoluteTracking;
   fill(6+6*j,m);flags|=1<<j;

    if(!actions.on){
     VRControllerState_t st={};
     if(!sys->GetControllerState(id,&st,sizeof(st)))continue;
     triggerValid[j]=true;
     if(j){pauseValid=true;pause=(st.ulButtonPressed&ButtonMaskFromId(k_EButton_ApplicationMenu))!=0;}
     else{
      char type[128]={};
      sys->GetStringTrackedDeviceProperty(id,Prop_ControllerType_String,type,sizeof(type));
      potionValid=!strcmp(type,"oculus_touch");
      potion=(st.ulButtonPressed&ButtonMaskFromId(k_EButton_ApplicationMenu))!=0;
     }
     int axis=0;
     for(int i=0;i<5;i++)if(sys->GetInt32TrackedDeviceProperty(id,ETrackedDeviceProperty(Prop_Axis0Type_Int32+i))==k_eControllerAxis_Joystick){axis=i;break;}
     if(j){rx=st.rAxis[axis].x;ry=st.rAxis[axis].y;jump=!!(st.ulButtonPressed&ButtonMaskFromId(k_EButton_A));}
     else{lx=st.rAxis[axis].x;ly=st.rAxis[axis].y;xButton=!!(st.ulButtonPressed&ButtonMaskFromId(k_EButton_A));stickClick=!!(st.ulButtonPressed&ButtonMaskFromId(EVRButtonId(k_EButton_Axis0+axis)));}
     triggers[j]=(st.ulButtonPressed&ButtonMaskFromId(k_EButton_SteamVR_Trigger))||st.rAxis[1].x>(ui.held[j]?.35:.7);
     // Left hand finger poses in the game: 8 = grip (middle, ring, little closed), 16 = trigger (index closed).
     if(!j)flags|=((st.ulButtonPressed&ButtonMaskFromId(k_EButton_Grip))?8:0)|(triggers[0]?16:0);
    }
    auto &p=m.m;
    int offset=6+6*j;
    if(menu||launcher)ui.pointer[j].project(val[offset+1]*.001,val[offset+2]*.001,val[offset]*.001,
       -p[0][2]*c-p[2][2]*s,-p[1][2],-p[0][2]*s+p[2][2]*c,aspect);
  }
  if(actions.on){
   auto s=actions.read();
   pause=s.pause;pauseValid=s.pauseValid;
   potion=s.potion;potionValid=s.potionValid;
   for(int j=0;j<2;j++)triggerValid[j]=s.triggerValid[j];
   lx=s.lx;ly=s.ly;rx=s.rx;ry=s.ry;jump=s.jump;xButton=s.spell;stickClick=s.sprint;
   triggers[0]=s.leftTrigger>(ui.held[0]?.35:.7);triggers[1]=s.cast>(ui.held[1]?.35:.7);
   if(flags&1)flags|=(s.leftGrip?8:0)|(triggers[0]?16:0);
  }
  // SteamVR has the controllers only while its panel's laser is on. The panel alone is not enough: when its page failed to
  // load (2026-12-22), the launcher trigger and B stayed dead for that whole SteamVR run.
  bool panel=VROverlay()->IsDashboardVisible(),laser=sys->IsSteamVRDrawingControllers();
  {static int was=-1;int st=panel+2*laser;if(st!=was){was=st;printf("SteamVR panel: open %d, laser %d\n",panel,laser);}}
  bool focused=GetForegroundWindow()==window&&!(panel&&laser);
  frontClick.update(window,focused&&launcher,now);
  bool drink=potionKey.update(potion,focused&&play&&now-last<300&&potionValid&&(flags&1)&&
                              !hud.vendor&&!strstr(info," scene 1"),now);
  if(pauseKey.tap(pause,focused&&!launcher&&pauseValid&&(flags&2))&&escapeTap(window))
   puts("Controller B: Escape");
  if(launcher){
   front.hover(focused?ui.pointer:nullptr);
   bool handled=false;
   for(int j=1;j>=0;--j){
    ui.held[j]=triggers[j];
    if(frontTap[j].tap(triggers[j],focused&&triggerValid[j]&&(flags&(1<<j)))&&!handled&&!frontClick.target)
     handled=front.trigger(ui.pointer[j],cfg)||frontClick.begin(window,ui.pointer[j],now);
   }
   return;
  }
  {int c=ui.clicks;for(int i=0;i<2;i++)if(ui.input(i,triggers[i],mainMenu,menu,cfg))save();
   if(ui.clicks!=c)printf("Menu click at %d%% %d%%\n",ui.cx/100,ui.cy/100);}
  cfg.update(play,lx,ly,rx,jump,dt,stickClick);
  // Counted always; the game uses an arrow only during a spell lesson, where it also ignores the stick's turning.
  {int d=arrow.update(play?rx:0,play?ry:0);if(d>=0){++arrows;arrowDir=d;}}
  keys(GetForegroundWindow()==window?cfg.keys|(play&&triggers[1]?16:0)|(drink?32:0):0);
  cfg.align(val);
  int size=snprintf(buf,sizeof(buf),"VR2 %d %d %d %d %d %d %d %d ",flags|(flags&2?4:0),serial,
    int(remainder(cfg.yaw,360.)*k*3.14159265/180.),cfg.jumps,cfg.speed,ui.clicks,ui.cx,ui.cy);
  for(int v:val)size+=snprintf(buf+size,sizeof(buf)-size,"%d ",v);
  // The game reads one packet per tick, so wait for the answer to the latest one. Unanswered (loading, or a lost reply):
  // send again after 1 s, so a 2 s load leaves about 2 packets queued, not 20 (which delayed every pose for a minute).
  if(!replied&&now-sentAt<1000)return;
  sentAt=now;
  frameId=(frameId+1)&255;sent[frameId]=poses[0].mDeviceToAbsoluteTracking;sentTick[frameId]=now;
  // Then buttons held, 1 = A (right), 2 = X (left; OpenVR reports it as the left hand's A), 4 = right trigger;
  // last the lesson arrow count and direction.
  size+=snprintf(buf+size,sizeof(buf)-size,"%d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d ",eye,halfIpd,fov,frameId,portalScale,debugMarks,
    handFix[0],handFix[1],handFix[2],handFix[3],handFix[4],handFix[5],handFix[6],handFix[7],sequential,
    (jump?1:0)|(xButton?2:0)|(triggers[1]?4:0),arrows,arrowDir);
  send(sock,buf,size,0);
 }
};
