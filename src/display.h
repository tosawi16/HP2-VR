#pragma once
static void renderUI(HDC dc,unsigned* pixels,int width,int height,Bridge& b,bool stereo){
 auto &ui=b.ui;auto &cfg=b.cfg;
 if(b.menu||b.launcher){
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
// Vendor menu texture (RGBA, w x h, see HudState): the vendor's Yes/No below the centre, the one the wand points at lit.
// No wand dot: redrawing the overlay for every wand move (SetOverlayRaw ~30 times a second) made the menu flicker.
// Health, spells and bars are the game's own HUD now (the user wanted the game's HUD, not drawn copies).
static void drawHud(const HudState& s,unsigned char* rgba,int w,int h){
 static HDC dc=CreateCompatibleDC(nullptr);static unsigned* px=nullptr;static HBITMAP bmp=nullptr;static int bw=0,bh=0;
 if(!bmp||bw!=w||bh!=h){
  if(bmp)DeleteObject(bmp);
  BITMAPINFO bi={};bi.bmiHeader={sizeof(BITMAPINFOHEADER),w,-h,1,32};
  bmp=CreateDIBSection(dc,&bi,DIB_RGB_COLORS,(void**)&px,nullptr,0);SelectObject(dc,bmp);bw=w;bh=h;
 }
 const COLORREF key=RGB(255,0,255),gold=RGB(255,210,121);
 auto fill=[&](int l,int t,int r,int b,COLORREF c){RECT rc={l,t,r,b};SetDCBrushColor(dc,c);FillRect(dc,&rc,(HBRUSH)GetStockObject(DC_BRUSH));};
 fill(0,0,w,h,key);
 auto at=[&](double u,double t,int& x,int& y){hudPixel(u,t,w,x,y);};
 auto font=CreateFontA(-h/16,0,0,0,FW_SEMIBOLD,0,0,0,DEFAULT_CHARSET,0,0,NONANTIALIASED_QUALITY,0,"Segoe UI");
 auto old=SelectObject(dc,font);SetBkMode(dc,TRANSPARENT);
 if(s.vendor){
  const char* labels[2]={"Yes","No"};
  for(int i=0;i<2;i++){
   int l,t,r,b;at(i?.03:-.30,-.10,l,t);at(i?.30:-.03,-.26,r,b);
   bool lit=s.pick==i+1;
   fill(l,t,r,b,lit?gold:RGB(120,90,50));fill(l+3,t+3,r-3,b-3,lit?RGB(38,90,97):RGB(18,32,51));
   RECT rc={l,t,r,b};SetTextColor(dc,lit?RGB(250,244,225):gold);DrawTextA(dc,labels[i],-1,&rc,DT_CENTER|DT_SINGLELINE|DT_VCENTER);
  }
 }
 SelectObject(dc,old);DeleteObject(font);GdiFlush();
 for(int i=0;i<w*h;i++){
  unsigned p=px[i]&0xffffff;unsigned char* o=rgba+4*i;
  o[0]=(p>>16)&255;o[1]=(p>>8)&255;o[2]=p&255;o[3]=p==0xff00ffu?0:235;
 }
}
// Vignette texture: clear centre, dark ring, for an overlay spanning tangent +-1.6 at 1 m (RGBA).
static void vignette(unsigned char* rgba,int n){
 for(int y=0;y<n;y++)for(int x=0;x<n;x++){
  double u=(2.*x/n-1)*1.6/1.4,v=(2.*y/n-1)*1.6/1.4;
  unsigned char* p=rgba+4*(y*n+x);p[0]=p[1]=p[2]=0;p[3]=(unsigned char)(240*fmin(1.,fmax(0.,(u*u+v*v-.25)*1.4)));
 }
}
