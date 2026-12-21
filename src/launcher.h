#pragma once
#include "controls.h"
#include <windows.h>
#include <windowsx.h>
#include <algorithm>
#include <cwchar>

// Only copy the five user settings. Comfort also carries the current heading,
// sprint state, etc. A menu operation must never reset those.
struct VRPreferences {
 int turn=3,walk=2,shade=2,height=150,sitting=0; // packaged HP2VR.ini
 static VRPreferences read(const Comfort& c){return {c.turn,c.walk,c.shade,c.height,c.sitting};}
 void apply(Comfort& c)const{
  c.turn=turn;c.walk=walk;c.shade=shade;c.height=height;c.sitting=sitting;
 }
 bool save()const{
  const char* names[]={"Turn","Walk","Vignette","HeightCm","Sitting"};
  int values[]={turn,walk,shade,height,sitting};
  for(int i=0;i<5;i++){
   char v[8];snprintf(v,sizeof(v),"%d",values[i]);
   if(!WritePrivateProfileStringA("HP2VR",names[i],v,".\\HP2VR.ini"))return false;
  }
  return true;
 }
};

struct LauncherOptions {
 enum {None,Open,Apply,Reset,Back,FirstRow,Count=FirstRow+15};
 bool open=false,failed=false;
 VRPreferences draft;
 RECT bounds={},buttons[Count]={};
 // The native three buttons are at x=.1011, w=.326 and y=.5+i*.147.
 // Keep every interactive control on the unused side of the main page.
 void layout(int w,int h){
  for(auto& r:buttons)r={};
  if(!open){
   int bw=int(w*.326),bh=int(h*.147),x=w-bw-int((w-bw)*.15);
   bounds={x,(h+1)/2,x+bw,(h+1)/2+bh};
   buttons[Open]={0,0,bw,bh};
   return;
  }
  bounds={int(w*.46),int(h*.355),int(w*.97),int(h*.97)};
  int width=bounds.right-bounds.left,height=bounds.bottom-bounds.top;
  auto rect=[&](double a,double b,double c,double d)->RECT{
   return {LONG(width*a+.5),LONG(height*b+.5),LONG(width*c+.5),LONG(height*d+.5)};
  };
  for(int row=0;row<5;row++){
   int k=FirstRow+row*3;
   double y=.133+row*.132;
   buttons[k]=rect(.39,y,.50,y+.11);
   buttons[k+1]=rect(.50,y,.85,y+.11);
   buttons[k+2]=rect(.85,y,.96,y+.11);
  }
  buttons[Apply]=rect(.035,.832,.30,.968);
  buttons[Reset]=rect(.31,.832,.72,.968);
  buttons[Back]=rect(.73,.832,.965,.968);
 }
 int hit(POINT p)const{
  for(int i=1;i<Count;i++)if(PtInRect(&buttons[i],p))return i;
  return None;
 }
 void select(int id,Comfort& cfg){
  if(!open){
   if(id==Open){draft=VRPreferences::read(cfg);open=true;failed=false;}
   return;
  }
  if(id==Back){open=false;return;}
  if(id==Reset){draft={};failed=false;return;}
  if(id==Apply){
   if(!draft.save()){VRPreferences::read(cfg).save();failed=true;return;}
   draft.apply(cfg);open=false;failed=false;return;
  }
  if(id<FirstRow||id>=Count)return;
  int n=id-FirstRow, step=n%3==0?-1:1;
  switch(n/3){
   case 0:draft.turn=(draft.turn+step+5)%5;break;
   case 1:draft.walk=(draft.walk+step+5)%5;break;
   case 2:draft.shade=(draft.shade+step+4)%4;break;
   case 3:draft.height=std::clamp(draft.height+step*5,120,200);break;
   case 4:draft.sitting^=1;break;
  }
 }
};

// A non-activating child of the existing M212 launcher. Both the window and
// the headset use the same back buffer, including hover state and hit boxes.
struct LauncherPanel:LauncherOptions {
 HWND parent=nullptr,child=nullptr;
 int width=0,height=0,pressed=0,pending=0;
 unsigned hot=0;
 bool dirty=true;
 HBITMAP art=nullptr,frame=nullptr;
 HANDLE embeddedFont=nullptr;
 HDC dc=nullptr;
 HGDIOBJ previous=nullptr;
 ~LauncherPanel(){
  detach();
  if(art)DeleteObject(art);
  if(embeddedFont)RemoveFontMemResourceEx(embeddedFont);
 }
 static bool mainPage(HWND w){
  wchar_t title[80]={};
  return GetWindowTextW(w,title,80)==4&&!wcscmp(title,L"Main");
 }
 void loadStyle(){
  if(!art)art=(HBITMAP)LoadImageW(nullptr,L"..\\help\\buttonUp.bmp",IMAGE_BITMAP,0,0,LR_LOADFROMFILE|LR_CREATEDIBSECTION);
  if(!embeddedFont){
   // Read only the game's embedded font. Never install a system font.
   HMODULE mod=LoadLibraryExW(L"..\\system\\MWindow.dll",nullptr,LOAD_LIBRARY_AS_DATAFILE|LOAD_LIBRARY_AS_IMAGE_RESOURCE);
   if(mod){
    HRSRC res=FindResourceW(mod,MAKEINTRESOURCEW(156),MAKEINTRESOURCEW(10));
    if(res){
     DWORD count=0;
     void* data=LockResource(LoadResource(mod,res));
     if(data)embeddedFont=AddFontMemResourceEx(data,SizeofResource(mod,res),nullptr,&count);
    }
    FreeLibrary(mod);
   }
  }
 }
 void releaseFrame(){
  if(dc){SelectObject(dc,previous);DeleteDC(dc);dc=nullptr;}
  if(frame){DeleteObject(frame);frame=nullptr;}
 }
 void detach(){
  if(child)DestroyWindow(child);
  parent=child=nullptr;open=failed=false;pending=pressed=0;hot=0;dirty=true;
  releaseFrame();
 }
 static LRESULT CALLBACK proc(HWND w,UINT msg,WPARAM wp,LPARAM lp){
  if(msg==WM_NCCREATE)SetWindowLongPtrW(w,GWLP_USERDATA,(LONG_PTR)((CREATESTRUCTW*)lp)->lpCreateParams);
  auto* self=(LauncherPanel*)GetWindowLongPtrW(w,GWLP_USERDATA);
  if(!self)return DefWindowProcW(w,msg,wp,lp);
  switch(msg){
   case WM_MOUSEACTIVATE:return MA_NOACTIVATE;
   case WM_ERASEBKGND:return 1;
   case WM_PAINT:{
    PAINTSTRUCT ps;HDC out=BeginPaint(w,&ps);
    if(self->dc)BitBlt(out,0,0,self->bounds.right-self->bounds.left,self->bounds.bottom-self->bounds.top,self->dc,0,0,SRCCOPY);
    EndPaint(w,&ps);return 0;
   }
   case WM_LBUTTONDOWN:
    self->pressed=self->hit({GET_X_LPARAM(lp),GET_Y_LPARAM(lp)});
    if(self->pressed)SetCapture(w);
    self->dirty=true;return 0;
   case WM_LBUTTONUP:{
    int id=self->hit({GET_X_LPARAM(lp),GET_Y_LPARAM(lp)});
    if(id&&id==self->pressed)self->pending=id;
    if(GetCapture()==w)ReleaseCapture();
    self->pressed=0;self->dirty=true;return 0;
   }
   case WM_CAPTURECHANGED:self->pressed=0;self->dirty=true;return 0;
   case WM_NCDESTROY:self->child=nullptr;break;
  }
  return DefWindowProcW(w,msg,wp,lp);
 }
 void paint(){
  int w=bounds.right-bounds.left,h=bounds.bottom-bounds.top;
  if(!dc)return;
  auto fill=[&](RECT r,COLORREF c){SetDCBrushColor(dc,c);FillRect(dc,&r,(HBRUSH)GetStockObject(DC_BRUSH));};
  auto font=[&](double px){
   return CreateFontW(-std::max(9,int(px*height/711+.5)),0,0,0,FW_BOLD,0,0,0,DEFAULT_CHARSET,
    OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,embeddedFont?L"Open Sans":L"Segoe UI");
  };
  HFONT normal=font(open?12:11),title=font(18);
  HGDIOBJ oldFont=SelectObject(dc,normal);
  SetBkMode(dc,TRANSPARENT);
  auto label=[&](RECT r,const wchar_t* s,COLORREF color,bool center=true){
   SetTextColor(dc,color);
   DrawTextW(dc,s,-1,&r,DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX|(center?DT_CENTER:DT_LEFT));
  };
  HDC src=CreateCompatibleDC(dc);
  HGDIOBJ oldBmp=art?SelectObject(src,art):nullptr;
  SetStretchBltMode(dc,HALFTONE);SetBrushOrgEx(dc,0,0,nullptr);
  auto button=[&](int id,const wchar_t* text){
   RECT r=buttons[id];int bw=r.right-r.left,bh=r.bottom-r.top;
   bool hover=(hot&(1u<<id))!=0;
   if(art)StretchBlt(dc,r.left,r.top,bw,bh,src,0,0,128,64,SRCCOPY);
   else fill(r,RGB(43,39,128));
   if(hover||pressed==id){
    // Match M212's translucent sea-green rollover.
    GdiFlush();
    BITMAP bm={};GetObject(frame,sizeof(bm),&bm);
    auto* p=(unsigned*)bm.bmBits;
    unsigned a=pressed==id?5:7;
    for(int y=r.top;y<r.bottom;y++)for(int x=r.left;x<r.right;x++){
     auto& v=p[y*w+x];unsigned b=20-a;
     v=((((v>>16)&255)*b+160*a)/20<<16)|((((v>>8)&255)*b+225*a)/20<<8)|(((v&255)*b+216*a)/20);
    }
   }
   if(pressed==id)OffsetRect(&r,0,1);
   if(text)label(r,text,hover?RGB(240,248,245):open?RGB(234,231,251):RGB(204,204,204));
   else{
    int x=(r.left+r.right)/2,y=(r.top+r.bottom)/2,d=std::max(3,bw/8);
    int dir=(id-FirstRow)%3==0?-1:1;
    POINT arrow[3]={{x+dir*d,y},{x-dir*d,y-d-2},{x-dir*d,y+d+2}};
    auto pen=SelectObject(dc,GetStockObject(NULL_PEN)),brush=SelectObject(dc,GetStockObject(DC_BRUSH));
    SetDCBrushColor(dc,RGB(240,230,200));Polygon(dc,arrow,3);
    SelectObject(dc,pen);SelectObject(dc,brush);
   }
  };
  if(!open)button(Open,L"VR Options");
  else{
   fill({0,0,w,h},RGB(91,81,128));fill({1,1,w-1,h-1},RGB(18,16,37));
   fill({3,3,w-3,h-3},RGB(57,54,96));
   for(int y=4;y<h-4;y++){
    int v=std::max(0,100-160*y/h);
    fill({4,y,w-4,y+1},RGB(11+v/9,10+v/6,24+v/3));
   }
   SelectObject(dc,title);
   label({0,0,w,h*11/100},failed?L"Could not save":L"VR Options",RGB(246,211,141));
   SelectObject(dc,normal);
   for(int y:{h*11/100,h*80/100})fill({w/20,y,w-w/20,y+1},RGB(114,95,110));
   const wchar_t* names[]={L"Turning",L"Walk speed",L"Vignette",L"Height",L"Play mode"};
   const wchar_t* turns[]={L"Snap 15\xB0",L"Snap 30\xB0",L"Snap 45\xB0",L"Smooth 60\xB0/s",L"Smooth 100\xB0/s"};
   const wchar_t* shades[]={L"Off",L"Low",L"Medium",L"High"};
   wchar_t walk[24],size[24];swprintf_s(walk,L"%d%%",40+15*draft.walk);swprintf_s(size,L"%d cm",draft.height);
   const wchar_t* values[]={turns[draft.turn],walk,shades[draft.shade],size,draft.sitting?L"Seated":L"Standing"};
   for(int i=0;i<5;i++){
    int k=FirstRow+3*i;
    label({w/18,buttons[k].top,buttons[k].left,buttons[k].bottom},names[i],RGB(223,220,234),false);
    button(k,nullptr);button(k+1,values[i]);button(k+2,nullptr);
   }
   button(Apply,L"Apply");button(Reset,L"Reset to Default");button(Back,L"Back");
  }
  if(oldBmp)SelectObject(src,oldBmp);
  DeleteDC(src);SelectObject(dc,oldFont);DeleteObject(normal);DeleteObject(title);
  GdiFlush();
 }
 void refresh(){
  if(!child||!dirty)return;
  layout(width,height);
  int w=bounds.right-bounds.left,h=bounds.bottom-bounds.top;
  BITMAP bm={};
  if(!frame||!GetObject(frame,sizeof(bm),&bm)||bm.bmWidth!=w||bm.bmHeight!=h){
   releaseFrame();
   BITMAPINFO bi={};bi.bmiHeader={sizeof(BITMAPINFOHEADER),w,-h,1,32};
   void* bits=nullptr;
   frame=CreateDIBSection(nullptr,&bi,DIB_RGB_COLORS,&bits,nullptr,0);
   dc=CreateCompatibleDC(nullptr);
   if(!dc||!frame){detach();return;}
   previous=SelectObject(dc,frame);
  }
  paint();dirty=false;
  SetWindowPos(child,HWND_TOP,bounds.left,bounds.top,w,h,SWP_NOACTIVATE|SWP_SHOWWINDOW);
  InvalidateRect(child,nullptr,FALSE);UpdateWindow(child);
 }
 void sync(HWND w,Comfort& c){
  RECT r={};
  if(!w||!mainPage(w)||!GetClientRect(w,&r)||r.right<200||r.bottom<200){if(parent)detach();return;}
  if(parent!=w||!child){
   detach();loadStyle();parent=w;
   WNDCLASSW wc={};wc.hInstance=GetModuleHandleW(nullptr);wc.lpfnWndProc=proc;
   wc.hCursor=LoadCursorW(nullptr,MAKEINTRESOURCEW(32512));wc.lpszClassName=L"HP2VRLauncherPanel";
   RegisterClassW(&wc);
   child=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_NOPARENTNOTIFY,wc.lpszClassName,L"VR Options",
    WS_CHILD|WS_CLIPSIBLINGS,0,0,0,0,w,nullptr,wc.hInstance,this);
   if(!child)return;
  }
  if(width!=r.right||height!=r.bottom){width=r.right;height=r.bottom;dirty=true;}
  MSG m;
  while(child&&PeekMessageW(&m,child,0,0,PM_REMOVE))DispatchMessageW(&m);
  if(pending&&GetForegroundWindow()==w){select(pending,c);dirty=true;}
  pending=0;
  refresh();
 }
 POINT local(Ray p)const{
  return {LONG(p.x*(width-1)+.5)-bounds.left,LONG(p.y*(height-1)+.5)-bounds.top};
 }
 bool trigger(Ray p,Comfort& cfg){
  if(!child||!p.valid())return false;
  POINT pt=local(p);
  if(pt.x<0||pt.y<0||pt.x>=bounds.right-bounds.left||pt.y>=bounds.bottom-bounds.top)return false;
  int id=hit(pt);
  if(id){select(id,cfg);dirty=true;refresh();}
  return true;
 }
 void hover(const Ray* pointers){
  if(!child)return;
  unsigned mask=0;POINT m={};
  if(GetCursorPos(&m)&&WindowFromPoint(m)==child&&ScreenToClient(child,&m))mask|=1u<<hit(m);
  if(pointers)for(int i=0;i<2;i++)if(pointers[i].valid())mask|=1u<<hit(local(pointers[i]));
  if(hot!=mask){hot=mask;dirty=true;refresh();}
 }
 void blit(HDC out)const{
  if(child&&dc)BitBlt(out,bounds.left,bounds.top,bounds.right-bounds.left,bounds.bottom-bounds.top,dc,0,0,SRCCOPY);
 }
};
