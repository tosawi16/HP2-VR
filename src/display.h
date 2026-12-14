#pragma once
static void renderUI(HDC dc,unsigned* pixels,int width,int height,Bridge& b,bool stereo){
 auto &ui=b.ui;auto &cfg=b.cfg;
 if(b.menu){
  int w=stereo?width/2:width,h=height;
  const COLORREF gold=RGB(255,210,121),ivory=RGB(250,244,225);
  auto box=[&](double x,double y,double right,double bottom,COLORREF color){
   RECT r={LONG(x*w),LONG(y*h),LONG(right*w),LONG(bottom*h)};
   SetDCBrushColor(dc,color);FillRect(dc,&r,(HBRUSH)GetStockObject(DC_BRUSH));return r;
  };
  auto button=[&](int id,double x,double y,double right,double bottom,const char* label){
   bool hot=ui.hit(ui.pointer[0])==id||ui.hit(ui.pointer[1])==id;
   box(x,y,right,bottom,hot?ivory:gold);
   RECT r=box(x+.002,y+.003,right-.002,bottom-.003,hot?RGB(38,90,97):RGB(18,32,51));
   SetTextColor(dc,hot?ivory:gold);DrawTextA(dc,label,-1,&r,DT_CENTER|DT_SINGLELINE|DT_VCENTER);
  };
  auto font=CreateFontA(-int(h*.035),0,0,0,FW_SEMIBOLD,0,0,0,DEFAULT_CHARSET,0,0,ANTIALIASED_QUALITY,0,"Segoe UI");
  auto old=SelectObject(dc,font);SetBkMode(dc,TRANSPARENT);
  if(b.mainMenu&&!ui.open)button(0,.035,.055,.265,.14,"VR Options");
  if(ui.open){
   box(.15,.07,.85,.91,gold);box(.153,.074,.847,.906,RGB(8,17,32));
   RECT title={0,LONG(h*.09),w,LONG(h*.19)};SetTextColor(dc,ivory);
   DrawTextA(dc,"VR Options",-1,&title,DT_CENTER|DT_SINGLELINE|DT_VCENTER);
   const char* turns[]={"Snap 15 degrees","Snap 30 degrees","Snap 45 degrees","Smooth 60 deg/s","Smooth 100 deg/s"};
   const char* levels[]={"Off","Low","Medium","High"};
   char line[80];
   snprintf(line,sizeof(line),"Turning    /    %s",turns[cfg.turn]);button(1,.19,.21,.81,.30,line);
   snprintf(line,sizeof(line),"Walk speed    /    %d%%",40+15*cfg.walk);button(2,.19,.322,.81,.412,line);
   snprintf(line,sizeof(line),"Motion vignette    /    %s",levels[cfg.shade]);button(3,.19,.434,.81,.524,line);
   snprintf(line,sizeof(line),"-      Character height    %d cm      +",cfg.height);button(4,.19,.546,.81,.636,line);
   button(5,.19,.658,.81,.748,cfg.sitting?"Play mode    /    Sitting":"Play mode    /    Standing");
   button(6,.19,.77,.81,.86,"Back");
  }
  SelectObject(dc,old);DeleteObject(font);
  for(int i=0;i<2;i++)if(ui.pointer[i].valid()){
   int x=int(w*ui.pointer[i].x),y=int(h*ui.pointer[i].y),r=height/95+2;
   auto brush=SelectObject(dc,GetStockObject(DC_BRUSH));SetDCBrushColor(dc,i?gold:RGB(103,230,255));
   Ellipse(dc,x-r,y-r,x+r,y+r);SelectObject(dc,brush);
  }
  GdiFlush();
 }
 // The motion vignette is a head-locked overlay (main.cpp), not drawn here.
 for(int i=0;i<width*height;i++)pixels[i]|=0xff000000u;
}
// Vignette texture: clear centre, dark ring, for an overlay spanning tangent +-1.6 at 1 m (RGBA).
static void vignette(unsigned char* rgba,int n){
 for(int y=0;y<n;y++)for(int x=0;x<n;x++){
  double u=(2.*x/n-1)*1.6/1.4,v=(2.*y/n-1)*1.6/1.4;
  unsigned char* p=rgba+4*(y*n+x);p[0]=p[1]=p[2]=0;p[3]=(unsigned char)(240*fmin(1.,fmax(0.,(u*u+v*v-.25)*1.4)));
 }
}
