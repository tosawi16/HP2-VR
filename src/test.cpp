#define NOMINMAX
#include <initializer_list>
#include <cmath>
#include "controls.h"
#include <cassert>
#include <cstdio>
#include "portalfix.h"
#include "turn.h"
#include "launcher.h"
static void launcherOptionsTest(){
 Comfort current;current.turn=1;current.walk=4;current.height=170;current.yaw=45;current.jumps=7;
 LauncherOptions o;
 for(int scale:{1,2}){
  int w=633*scale,h=711*scale;
  o.layout(w,h);
  assert(o.bounds.left>.56*w&&o.bounds.right<.91*w);
  assert(o.hit({w/7,h/14})==o.Open);
  o.select(o.Open,current);o.layout(w,h);
  assert(o.open&&o.draft.height==170&&o.draft.turn==1&&o.bounds.left>.43*w);
  for(int id=o.Apply;id<o.Count;id++){
   auto r=o.buttons[id];
   assert(o.hit({(r.left+r.right)/2,(r.top+r.bottom)/2})==id);
  }
  o.select(o.FirstRow,current);o.select(o.FirstRow+5,current);
  o.select(o.FirstRow+7,current);o.select(o.FirstRow+11,current);o.select(o.FirstRow+12,current);
  assert(o.draft.turn==0&&o.draft.walk==0&&o.draft.shade==3&&o.draft.height==175&&o.draft.sitting==1);
  for(int j=0;j<30;j++)o.select(o.FirstRow+11,current);
  assert(o.draft.height==200);
  for(int j=0;j<30;j++)o.select(o.FirstRow+9,current);
  assert(o.draft.height==120);
  o.select(o.Reset,current);
  assert(o.draft.turn==3&&o.draft.walk==2&&o.draft.shade==2&&o.draft.height==150&&!o.draft.sitting);
  o.select(o.Back,current);
  assert(!o.open&&current.height==170&&current.turn==1&&current.walk==4);
 }
 VRPreferences{}.apply(current);
 assert(current.turn==3&&current.height==150&&current.yaw==45&&current.jumps==7);
}
static unsigned long testFlags;static unsigned long seenFlags;static void* seenFrame;
static void fakeDrawWorld(void*,void* frame){seenFlags=testFlags;seenFrame=frame;}
static void portalfixTest(){
 unsigned char r[6];portalfix::redirect(r,portalfix::callRva,portalfix::slotRva);
 const unsigned char want[6]={0xFF,0x15,0x6D,0,0,0};assert(!memcmp(r,want,6));
 // Run the stub on a fake Render: DrawWorld sees the bit cleared, other bits kept, and the bit comes back.
 void* vt[37]={};vt[0x120/8]=(void*)fakeDrawWorld;void* render=vt;
 auto mem=(unsigned char*)VirtualAlloc(nullptr,4096,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE);
 portalfix::stub(mem,(unsigned long long)&testFlags);
 auto call=(void(*)(void*,void*))mem;int frame;
 testFlags=5;call(&render,&frame);assert(seenFlags==4&&testFlags==5&&seenFrame==&frame);
 testFlags=4;call(&render,&frame);assert(seenFlags==4&&testFlags==4);
 VirtualFree(mem,0,MEM_RELEASE);
}
static void hudTest(){
 char reply[]="clip 1920x1080 state PlayerWalking cam 3 scene 0 seq 0 hud 1 2 120 -150";
 HudState s;assert(s.parse(reply)&&s.vendor==1&&s.pick==2&&s.u==120&&s.t==-150);
 assert(!strcmp(reply,"clip 1920x1080 state PlayerWalking cam 3 scene 0 seq 0"));  // the log line keeps no HUD values
 char none[]="clip 1920x1080 seq 0";assert(!s.parse(none));
 int x,y;hudPixel(0,0,500,x,y);assert(x==250&&y==175);
 hudPixel(-.5,.35,500,x,y);assert(x==0&&y==0);
 hudPixel(.5,-.35,500,x,y);assert(x==500&&y==350);
}
static void arrowTest(){
 StickArrow a;
 assert(a.update(0,0)<0&&a.update(.5,0)<0);      // resting, half pushed
 assert(a.update(.9,.1)==3);                      // right
 assert(a.update(1,0)<0&&a.update(.5,.5)<0);      // held: no repeat until it comes back
 assert(a.update(.1,0)<0&&a.update(0,.8)==0);     // back to the middle, then up
 a.update(0,0);assert(a.update(-.8,.3)==2);       // left
 a.update(0,0);assert(a.update(.2,-.95)==1);      // down
 a.update(.2,.2);assert(a.update(0,-.8)==1);      // under 30% re-arms
}
int main(){
 launcherOptionsTest();
 hudTest();arrowTest();
 portalfixTest();
 PressEdge tapEdge;
 PotionPress potion;
 assert(!potion.update(true,true,100)&&!potion.update(false,true,110));
 assert(potion.update(true,true,120)&&potion.update(true,true,204));
 assert(!potion.update(true,true,205)&&!potion.update(true,true,500));
 assert(!potion.update(false,true,520)&&potion.update(true,true,530));
 assert(potion.update(false,true,540)&&!potion.update(false,false,550));
 assert(!potion.update(true,true,560));
 assert(!tapEdge.tap(true,true)&&!tapEdge.tap(false,true));
 assert(tapEdge.tap(true,true)&&!tapEdge.tap(true,true));
 assert(!tapEdge.tap(false,false)&&!tapEdge.tap(true,true));
 assert(!tapEdge.tap(false,true)&&tapEdge.tap(true,true));
 Ray pointer;pointer.project(.15,-.12,.35,.15,.1,1,16/9.);
 assert(pointer.valid()&&fabs(pointer.x-(.5+.3975/2.3))<1e-6&&pointer.y<.5);
 Comfort c;
 c.update(true,.1,0,.12,false,.01);assert(!c.keys&&!c.speed&&!c.fade);
 c.update(true,0,1,.9,true,.01);assert(c.keys==1&&c.speed==70&&c.yaw==30&&c.jumps==1&&c.fade>0);
 c.update(true,1,-1,.9,true,.01);assert(c.keys==10&&c.yaw==30&&c.jumps==1);
 c.update(true,0,0,0,false,.01);
 c.update(true,-1,0,-1,true,.01);assert(c.keys==4&&c.yaw==0&&c.jumps==2);
 c.turn=3;
 for(int i=0;i<100;i++)c.update(true,0,0,1,false,.01);
 assert(fabs(c.yaw-60)<.001);
 c.update(false,1,1,1,true,.05);assert(!c.keys&&!c.fade&&c.jumps==2);
 // Sprint: a stick click toggles 1.6x speed, a second click or letting go of the stick ends it.
 Comfort s;
 s.update(true,0,1,0,false,.01,true);assert(s.sprint&&s.speed==112);
 s.update(true,0,1,0,false,.01,true);assert(s.sprint&&s.speed==112);  // held, not a new click
 s.update(true,0,1,0,false,.01,false);s.update(true,0,1,0,false,.01,true);assert(!s.sprint&&s.speed==70);
 s.update(true,0,1,0,false,.01,false);s.update(true,0,1,0,false,.01,true);assert(s.sprint);
 s.update(true,0,0,0,false,.01,true);assert(!s.sprint&&!s.speed);
 s.update(true,0,1,0,false,.01,true);assert(!s.sprint&&s.speed==70);  // still held from before: no toggle
 Ray center;center.project(0,0,0,0,0,1,1.33);assert(center.x==.5&&center.y==.5);
 Ray miss;miss.project(0,0,0,0,0,-1,1.33);assert(!miss.valid());
 Menu m;
 for(int j=0;j<2;j++){
  m.pointer[j]=center;m.input(j,true,true,true,c);m.input(j,true,true,true,c);
  assert(m.clicks==j+1);m.input(j,false,true,true,c);
 }
 auto tap=[&](double x,double y){m.pointer[0]={x,y};m.input(0,true,true,true,c);m.input(0,false,true,true,c);};
 tap(.1,.1);assert(m.open);
 tap(.5,.25);tap(.5,.36);tap(.5,.47);assert(c.turn==4&&c.walk==3&&c.shade==3);
 tap(.7,.59);assert(c.height==155);
 int pose[18]={};pose[2]=80;pose[8]=-150;pose[14]=-250;
 c.align(pose);assert(pose[2]==130&&pose[8]==-100&&pose[14]==-200);
 tap(.5,.70);assert(c.sitting);
 c.align(pose);assert(pose[2]==50&&pose[8]==-180&&pose[14]==-280);
 for(int i=0;i<20;i++)tap(.3,.59);
 assert(c.height==120);
 for(int i=0;i<20;i++)tap(.7,.59);
 assert(c.height==200);
 tap(.5,.8);assert(!m.open&&m.clicks==2);
 m.input(0,true,false,false,c);assert(m.clicks==2);
 {
  // Index-like asymmetric eyes, 4:3 window.
  float raw[2][4]={{-1.39f,1.24f,-1.47f,1.47f},{-1.24f,1.39f,-1.47f,1.47f}},box[2][4];
  double t=fitStereo(raw,4/3.,box);
  assert(fabs(t-1.96)<1e-6);
  assert(fabs(box[0][1])<1e-6&&fabs(box[0][3]-1)<1e-6);
  assert(box[0][0]>0&&box[0][2]<1&&fabs(box[0][0]-(1-box[1][2]))<1e-6);
  float sq[2][4]={{-1,1,-1,1},{-1,1,-1,1}};
  assert(fitStereo(sq,1,box)==1&&box[1][0]==0&&box[1][3]==1);
  assert(fitStereo(sq,1,box,2)==2&&box[0][0]==.25f&&box[0][3]==.75f);
  const float whole[2][4]={{0,0,1,1},{0,0,1,1}};
  // Quest 2: 44 deg up (bottom 0.966), 55 deg down (top -1.428). Up is the smaller, top part of the picture.
  float q2[2][4]={{-1.376f,.839f,-1.428f,.966f},{-.839f,1.376f,-1.428f,.966f}};
  vr::HmdMatrix34_t head={};head.m[0][0]=head.m[1][1]=head.m[2][2]=1;head.m[0][3]=.16f;
  for(double angle:{-.1,0.,.1}){
   auto predicted=turnPose(head,angle);
   double expected=angle==0?0:angle-copysign(.0035,angle);
   assert(fabs(turnAngle(head,predicted,2.56,q2,whole)-expected)<1e-6);
   assert(turnAngle(head,predicted,1.376,q2,whole)==0);
   assert(fabs(turnPose(predicted,-angle).m[0][0]-1)<1e-6&&predicted.m[0][3]==head.m[0][3]);
  }
  // Cross the old threshold in both directions. No discontinuities or
  // motion gain at the transition; keep the existing fast-turn margin.
  double prior=0;
  for(int i=0;i<=20000;i++){
   double a=i*.00001;
   double applied=turnAngle(head,turnPose(head,a),2.56,q2,whole);
   assert(applied>=prior&&applied-prior<=.0000101);
   assert(applied<=a+1e-7&&applied<=.18);
   assert(fabs(applied+turnAngle(head,turnPose(head,-a),2.56,q2,whole))<1e-7);
   prior=applied;
  }
  assert(fabs(prior-.18)<1e-6);
  {
   // Full frames' eye pictures, as main.cpp asks for them in a 1920x1080 window: each holds its lens crop and turnSpare
   // to both sides, no more, at the pixel count asked for and with square pixels.
   const double aspect=16/9.,tg=tan(125*3.14159265358979/360)*aspect*.75;float uv[2][4];
   eyeBounds(q2,aspect,tg,box);
   for(double pixels:{2560*1440.,3200*1800.}){
    EyePictures p=eyePictures(q2,tg,box,aspect,pixels);const float* b=p.box[0];
    assert(p.w%8==0&&p.h%8==0&&fabs(p.w*double(p.h)/pixels-1)<.01);
    assert(fabs(p.w/((b[2]-b[0])*aspect)/(p.h/(b[3]-b[1]))-1)<.01);
    lensBounds(0,box,p.box,uv);
    assert(uv[0][0]>.03&&uv[0][2]<.97&&fabs(uv[0][1])<1e-6&&fabs(uv[0][3]-1)<1e-6&&fabs(uv[0][0]-(1-uv[1][2]))<1e-5);
    for(int side:{-1,1}){
     double a=turnAngle(head,turnPose(head,.3*side),tg,q2,p.box);
     assert(fabs(a-turnSpare*side)<1e-5);
    }
    printf("eye pictures %ux%u, lens %.0fx%.0f\n",p.w,p.h,(uv[0][2]-uv[0][0])*p.w,(uv[0][3]-uv[0][1])*p.h);
   }
  }
  eyeBounds(q2,1,2,box);
  assert(fabs(box[0][1]-(.5-.966/4))<1e-6&&fabs(box[0][3]-(.5+1.428/4))<1e-6);
  static unsigned px[100*10];
  for(int eye=0;eye<2;eye++)for(int id : {0,1,170,255}){
   int bits=1|eye<<2|id<<3;
   for(int i=0;i<11;i++)px[4*100+i*8+4]=(bits>>i&1)?0xffd0d0d0u:0xff202020u;
   assert(readTag(px,100,10)==(eye<<8|id));
  }
  // The same tag under a fade to about 20%: white 0x30, black 0x06.
  for(int i=0;i<11;i++)px[4*100+i*8+4]=((1|170<<3)>>i&1)?0xff303030u:0xff060606u;
  assert(readTag(px,100,10)==170);
  px[4*100+4]=0;assert(readTag(px,100,10)==-1);
  assert(readTag(px,80,10)==-1);
  for(int i=0;i<11;i++)px[4*100+i*4+2]=(i==0||i==3)?0xffffffffu:0;
  assert(readTag(px,100,10,4)==1);
 }
 puts("OK");
}
