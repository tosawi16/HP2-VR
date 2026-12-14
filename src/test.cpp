#include <initializer_list>
#include <cmath>
#include "controls.h"
#include <cassert>
#include <cstdio>
#include "portalfix.h"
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
int main(){
 portalfixTest();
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
  // Quest 2: 44 deg up (bottom 0.966), 55 deg down (top -1.428). Up is the smaller, top part of the picture.
  float q2[2][4]={{-1.376f,.839f,-1.428f,.966f},{-.839f,1.376f,-1.428f,.966f}};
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
