#pragma once
#include <math.h>
#include <stdio.h>
#include <string.h>
// raw: each eye's OpenVR GetProjectionRaw tangents {left,right,top,bottom} (left/top negative).
// Returns tan(half horizontal FOV) of one symmetric game render at this aspect that covers both eyes;
// box gets each eye's {uMin,vMin,uMax,vMax} inside that render.
inline void eyeBounds(const float raw[2][4],double aspect,double t,float box[2][4]);
// minT: a wider render than needed (the game takes whole degrees of FOV); the bounds then crop it.
inline double fitStereo(const float raw[2][4],double aspect,float box[2][4],double minT=0){
 double h=0,v=0;
 for(int e=0;e<2;e++){h=fmax(h,fmax(fabs(raw[e][0]),fabs(raw[e][1])));v=fmax(v,fmax(fabs(raw[e][2]),fabs(raw[e][3])));}
 double t=fmax(fmax(h,v*aspect),minT);
 eyeBounds(raw,aspect,t,box);
 return t;
}
// Texture bounds of each eye inside a picture spanning tangent t across its half width.
// OpenVR's "top" is the downward tangent (negative) and "bottom" the upward one: Quest 2 gives top -1.43 (55 deg down), bottom 0.97 (44 deg up).
inline void eyeBounds(const float raw[2][4],double aspect,double t,float box[2][4]){
 for(int e=0;e<2;e++){
  box[e][0]=float(.5+raw[e][0]/(2*t));box[e][1]=float(.5-raw[e][3]*aspect/(2*t));
  box[e][2]=float(.5+raw[e][1]/(2*t));box[e][3]=float(.5-raw[e][2]*aspect/(2*t));
 }
}
// Frame tag drawn by VRConsole.PostRender: 11 blocks of 8x8 px, white, black, eye, 8 frame id bits.
// px is BGRA. bw: block width in pixels (the game's canvas units can be narrower than pixels). Returns eye<<8|id, or -1 when the frame has no tag.
inline int readTag(const unsigned* px,int width,int height,int bw=8){
 if(bw<2||width<11*bw||height<8)return -1;
 // Threshold halfway between the white and black blocks: the game's fades (zone loads, damage) dim the whole frame, tag included.
 auto green=[&](int i){return int((px[4*width+i*bw+bw/2]>>8)&255);};
 int white=green(0),black=green(1);
 if(white-black<24)return -1;
 int bits=0;
 for(int i=0;i<11;i++)if(2*green(i)>white+black)bits|=1<<i;
 return ((bits>>2)&1)<<8|bits>>3;
}
struct Ray {
 double x=-1,y=-1;
 bool valid()const{return x>=0&&x<=1&&y>=0&&y<=1;}
 void project(double right,double up,double forward,double dx,double dy,double dz,double aspect){
  if(dz<.01||forward>=2)return;
  double t=(2-forward)/dz;
  x=.5+(right+t*dx)/2.3;y=.5-(up+t*dy)*aspect/2.3;
 }
};
// Require a release after focus or tracking changes. Holding a trigger must
// never select the next launcher page as it appears under the same pointer.
struct PressEdge {
 bool armed=false;
 bool tap(bool down,bool enabled){
  bool fire=enabled&&armed&&down;
  armed=enabled&&!down;
  return fire;
 }
};
// Keep a short press visible across game ticks, even on a quick tap.
struct PotionPress {
 PressEdge edge;
 unsigned long long until=0;
 bool update(bool held,bool enabled,unsigned long long now){
  if(edge.tap(held,enabled)&&now>=until)until=now+85;
  if(!enabled)until=0;
  return now<until;
 }
};
struct Comfort {
 int turn=1,walk=2,shade=2,height=150,sitting=0;
 void align(int* pose)const{
  // 150 cm corresponds to Harry's original 138 cm eye line.
  int offset=10*(height-150)-(sitting?pose[2]:0);
  for(int i=2;i<18;i+=6)pose[i]+=offset;
 }
 bool latched=false,down=false,clicked=false,sprint=false;
 double yaw=0,fade=0;
 int jumps=0,speed=0,keys=0;
 // click: left stick pressed. A click toggles sprint (1.6x walk speed); letting go of the stick ends it.
 void update(bool play,double x,double y,double r,bool a,double dt,bool click=false){
  dt=fmin(.05,fmax(0.,dt));keys=speed=0;
  if(!play){latched=true;down=a;clicked=click;fade=0;sprint=false;return;}
  if(a&&!down)++jumps;
  down=a;
  if(click&&!clicked)sprint=!sprint;
  clicked=click;
  double magnitude=fmin(1.,hypot(x,y));
  if(magnitude>.2){
   if(fabs(x)>.4142*fabs(y))keys|=x>0?8:4;
   if(fabs(y)>.4142*fabs(x))keys|=y>0?1:2;
   speed=int((.2+.8*(magnitude-.2)/.8)*(40+walk*15)*(sprint?1.6:1));
  }else sprint=false;
  double delta=0;
  if(fabs(r)<.3)latched=false;
  if(turn<=2){
   if(fabs(r)>.7&&!latched){delta=copysign(15*(turn+1),r);latched=true;}
  }else if(fabs(r)>.2)delta=copysign((fabs(r)-.2)/.8*(turn==3?60:100)*dt,r);
  yaw+=delta;
  double target=shade/3.*fmax(fmin(1.,speed*.01),delta!=0?1.:0.);
  fade+= (target-fade)*fmin(1.,dt*(target>fade?10:4));
  if(turn<=2&&delta!=0)fade=shade/3.;
 }
};
// Spell lesson arrows from the right stick: pushed past 70% it is the lesson's arrow that way (0 up, 1 down, 2 left,
// 3 right; -1 none), and it must come back under 30% before the next one. The game's own lesson still judges timing and
// direction. (Wand flicks came first and were impractical to play.)
struct StickArrow {
 bool held=false;
 int update(double x,double y){
  double m=hypot(x,y);
  if(m<.3)held=false;
  if(held||m<.7)return -1;
  held=true;
  return fabs(x)>fabs(y)?(x<0?2:3):(y>0?0:1);
 }
};
// Vendor menu from the game's reply (VRLink.HudLine), drawn by HP2VR.exe as a head-locked overlay 2 m ahead.
// The overlay spans tangent -0.5..0.5 across and -0.35..0.35 up; the vendor buttons match VRLink.Vendor's pick test.
struct HudState {
 int vendor=0,pick=0,u=9999,t=9999;
 bool operator==(const HudState& o)const{return vendor==o.vendor&&pick==o.pick&&u==o.u&&t==o.t;}
 // reply: the text after "1 "; " hud " and what follows are parsed and cut off. Returns false when there is no HUD part.
 bool parse(char* reply){
  char* h=strstr(reply," hud ");if(!h)return false;
  HudState n;
  bool ok=sscanf(h+5,"%d %d %d %d",&n.vendor,&n.pick,&n.u,&n.t)==4;
  *h=0;if(ok)*this=n;return ok;
 }
};
static const double hudU=.5,hudV=.35;
// Overlay pixel for a tangent (u right, t up) on a texture w wide.
inline void hudPixel(double u,double t,int w,int& x,int& y){x=int((u+hudU)/(2*hudU)*w);y=int((hudV-t)/(2*hudU)*w);}
struct Menu {
 bool open=false,held[2]={};
 Ray pointer[2];int clicks=0,cx=0,cy=0;
 int hit(Ray p)const{
  if(!p.valid())return -1;
  if(!open)return p.x>=.035&&p.x<=.265&&p.y>=.055&&p.y<=.14?0:-1;
  if(p.x<.19||p.x>.81)return -1;
  for(int i=0;i<6;i++)if(p.y>=.21+i*.112&&p.y<=.30+i*.112)return i+1;
  return -1;
 }
 bool input(int hand,bool pressed,bool main,bool menu,Comfort& cfg){
  bool tap=pressed&&!held[hand];held[hand]=pressed;
  if(!main)open=false;
  Ray p=pointer[hand];
  if(!menu||!tap||!p.valid())return false;
  int item=main?hit(p):-1;
  if(item==0)open=true;
  else if(item==1)cfg.turn=(cfg.turn+1)%5;
  else if(item==2)cfg.walk=(cfg.walk+1)%5;
  else if(item==3)cfg.shade=(cfg.shade+1)%4;
  else if(item==4)cfg.height=int(fmin(200,fmax(120,cfg.height+(p.x<.5?-5:5))));
  else if(item==5)cfg.sitting^=1;
  else if(item==6)open=false;
  else if(!open){cx=int(p.x*10000);cy=int(p.y*10000);++clicks;}
  return item>0&&item<6;
 }
};
