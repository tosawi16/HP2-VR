#include "controls.h"
using namespace vr;
struct Bridge {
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
 Comfort cfg;Menu ui;bool mainMenu=false,menu=false;
 int heldKeys=0;ULONGLONG prev=0;
 void keys(int next){
  // Bits 0-3: W S A D. Bit 4: left mouse button, the game's AltFire (hold to aim a spell, release to cast).
  for(int j=0;j<5;j++)if((heldKeys^next)&(1<<j)){
   INPUT in={};bool down=next&(1<<j);
   if(j==4){in.type=INPUT_MOUSE;in.mi.dwFlags=down?MOUSEEVENTF_LEFTDOWN:MOUSEEVENTF_LEFTUP;}
   else{in.type=INPUT_KEYBOARD;in.ki.wVk="WSAD"[j];in.ki.wScan=MapVirtualKeyA(in.ki.wVk,MAPVK_VK_TO_VSC);
    in.ki.dwFlags=down?0:KEYEVENTF_KEYUP;}
   if(SendInput(1,&in,sizeof(in)))heldKeys^=1<<j;
  }
 }
 void idle(){
  keys(0);cal=false;play=menu=mainMenu=ui.open=false;last=0;
  cfg.update(false,0,0,0,false,0);
 }
 void save(){
  const char* names[]={"Turn","Walk","Vignette","HeightCm","Sitting"};
  int values[]={cfg.turn,cfg.walk,cfg.shade,cfg.height,cfg.sitting};
  for(int i=0;i<5;i++){char v[8];snprintf(v,sizeof(v),"%d",values[i]);WritePrivateProfileStringA("HP2VR",names[i],v,".\\HP2VR.ini");}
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
 ~Bridge(){keys(0);Sleep(300);closesocket(sock);WSACleanup();}
 void frame(IVRSystem* sys,bool reset,double aspect,HWND window){
  ULONGLONG now=GetTickCount64();char buf[512];int len;
  bool replied=false;
  while((len=recv(sock,buf,sizeof(buf),0))>0){
   last=now;replied=true;play=buf[0]=='1';mainMenu=buf[0]=='M';menu=mainMenu||buf[0]=='U';
   if(play&&len>2){int n=len-2<int(sizeof(info))-1?len-2:int(sizeof(info))-1;memcpy(info,buf+2,n);info[n]=0;}
  }
  // A playing game that goes quiet is most likely loading part of the level: hold VR for 2 s instead of 0.3 s.
  if(now-last>(play?2000u:300u))play=menu=mainMenu=false;
  if(!mainMenu)ui.open=false;
  double dt=(now-prev)*.001;prev=now;
  double lx=0,ly=0,rx=0;bool jump=false,stickClick=false,triggers[2]={};
  TrackedDevicePose_t poses[k_unMaxTrackedDeviceCount]={};
  sys->GetDeviceToAbsoluteTrackingPose(TrackingUniverseStanding,float(play?(lag+.025<.1?lag+.025:.1):0),poses,k_unMaxTrackedDeviceCount);
  if(!poses[0].bPoseIsValid){idle();return;}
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

    VRControllerState_t st={};
    if(!sys->GetControllerState(id,&st,sizeof(st)))continue;
    int axis=0;
    for(int i=0;i<5;i++)if(sys->GetInt32TrackedDeviceProperty(id,ETrackedDeviceProperty(Prop_Axis0Type_Int32+i))==k_eControllerAxis_Joystick){axis=i;break;}
    if(j){rx=st.rAxis[axis].x;jump=!!(st.ulButtonPressed&ButtonMaskFromId(k_EButton_A));}
    else{lx=st.rAxis[axis].x;ly=st.rAxis[axis].y;stickClick=!!(st.ulButtonPressed&ButtonMaskFromId(EVRButtonId(k_EButton_Axis0+axis)));}
    triggers[j]=(st.ulButtonPressed&ButtonMaskFromId(k_EButton_SteamVR_Trigger))||st.rAxis[1].x>(ui.held[j]?.35:.7);
    // Left hand finger poses in the game: 8 = grip (middle, ring, little closed), 16 = trigger (index closed).
    if(!j)flags|=((st.ulButtonPressed&ButtonMaskFromId(k_EButton_Grip))?8:0)|(triggers[0]?16:0);
    auto &p=m.m;
    int offset=6+6*j;
    if(menu)ui.pointer[j].project(val[offset+1]*.001,val[offset+2]*.001,val[offset]*.001,
       -p[0][2]*c-p[2][2]*s,-p[1][2],-p[0][2]*s+p[2][2]*c,aspect);
  }
  for(int i=0;i<2;i++)if(ui.input(i,triggers[i],mainMenu,menu,cfg))save();
  cfg.update(play,lx,ly,rx,jump,dt,stickClick);
  keys(GetForegroundWindow()==window?cfg.keys|(play&&triggers[1]?16:0):0);
  cfg.align(val);
  int size=snprintf(buf,sizeof(buf),"VR2 %d %d %d %d %d %d %d %d ",flags|(flags&2?4:0),serial,
    int(remainder(cfg.yaw,360.)*k*3.14159265/180.),cfg.jumps,cfg.speed,ui.clicks,ui.cx,ui.cy);
  for(int v:val)size+=snprintf(buf+size,sizeof(buf)-size,"%d ",v);
  // The game takes one packet per tick, so wait for its reply (or 100 ms) to keep the queue empty.
  if(!replied&&now-sentAt<100)return;
  sentAt=now;
  frameId=(frameId+1)&255;sent[frameId]=poses[0].mDeviceToAbsoluteTracking;sentTick[frameId]=now;
  size+=snprintf(buf+size,sizeof(buf)-size,"%d %d %d %d %d %d %d %d %d %d %d %d %d %d %d ",eye,halfIpd,fov,frameId,portalScale,debugMarks,
    handFix[0],handFix[1],handFix[2],handFix[3],handFix[4],handFix[5],handFix[6],handFix[7],sequential);
  send(sock,buf,size,0);
 }
};
