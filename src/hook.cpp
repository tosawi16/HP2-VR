// hp2vrhook.dll: loaded into Game.exe by HP2VR.exe.
// 1. Hooks IDXGISwapChain::Present/Present1 and copies each finished frame into a shared texture, so HP2VR.exe gets it
//    straight from the game's GPU instead of waiting for the desktop compositor and Windows Graphics Capture.
// 2. Full frames (idea of The-Logeen/HP2VR, MIT; done here without drawing the game twice): VRLink sends the head's
//    view every tick (UDP 127.0.0.1:27944). URender::CreateMasterFrame puts the camera at the left eye. The engine
//    prepares the frame once; every D3D11 draw of URender::DrawWorld is issued twice, into two copies of the game's
//    targets, for the right eye with the projection moved by the eye distance. This works because the renderer
//    (ICBINDx11, github.com/metallicafan212/ICBINDx11Drv, MIT; its shaders are in the game's Shaders folder) gets points
//    in camera space and only multiplies them by Proj (cbuffer b0). The game's own HUD, drawn after the world, goes into
//    both eyes unmoved and shrunk to the middle of the view, where the lenses show it. The renderer's last pass (gamma,
//    to the back buffer) runs for each eye, and both eyes are shared side by side.
//    The game's view is one wide symmetric picture around both eyes, about a third of which each lens shows. The copies
//    hold only that part, at a size of their own (EyePictures): the viewport is moved and stretched, so every draw keeps
//    its direction, also those without Proj, and the engine still culls for the wide view. The window shows the left eye.
// Build: cl /LD /O2 /MT hook.cpp d3d11.lib dxgi.lib user32.lib ws2_32.lib psapi.lib /Fe:hp2vrhook.dll
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include "sharedframe.h"
#include <dxgi1_2.h>
#include <psapi.h>
#include <mmsystem.h>
#pragma comment(lib,"winmm.lib")
#include <math.h>
#include <stdarg.h>
#include <intrin.h>

typedef HRESULT(STDMETHODCALLTYPE* PresentFn)(IDXGISwapChain*,UINT,UINT);
typedef HRESULT(STDMETHODCALLTYPE* Present1Fn)(IDXGISwapChain1*,UINT,UINT,const DXGI_PRESENT_PARAMETERS*);
static PresentFn origPresent;static Present1Fn origPresent1;
static HANDLE mapping;static SharedFrame* hdr;
static ID3D11Device* dev;static ID3D11DeviceContext* ctx;
static ID3D11Texture2D* shared;static IDXGIKeyedMutex* km;static HANDLE sharedHandle;static ID3D11Texture2D* resolved;
static volatile LONG ready;
// Full frames, set by hookDraw for one frame: stereo on, the frame id it was drawn for, frames whose right eye never
// reached the back buffer (full frames then stop).
static bool stereoFrame;static int frameTag=-1,missedRight;
static bool repeat;  // this frame would show the last head pose again: no world, no present (see hookDraw)
static ID3D11Texture2D* eyeOf(ID3D11Resource* r,int e);
// The eye pictures of the frame being drawn; askFailed: the asked size could not be made, so the back buffer's is used.
static EyePictures eye;static bool askFailed;
static void pickEyes(UINT w,UINT h);
static void stereoOff();static bool own;static bool worldDrawn();static bool ensureContext();
// Trace (HP2VR-hook.txt next to the DLL): what the renderer does in a few full frames, to see where the right eye is
// lost. One frame after 300 world frames and one just before full frames would turn off; at most 4 frames a game.
static bool tracing;static int traced;
static LONG drawsSeen,drawsOther,drawsOff,repatches;static void* otherCtx;  // for the trace: hooked draws since the last trace line
static void STDMETHODCALLTYPE hkDraw(ID3D11DeviceContext* c,UINT n,UINT first);
static void trace(const char* f,...){
 if(!tracing)return;
 static HANDLE file=INVALID_HANDLE_VALUE;
 if(file==INVALID_HANDLE_VALUE){
  wchar_t path[MAX_PATH];HMODULE self;
  GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,(LPCWSTR)&trace,&self);
  DWORD n=GetModuleFileNameW(self,path,MAX_PATH);wchar_t* slash=wcsrchr(path,L'\\');if(!n||!slash)return;
  wcscpy_s(slash+1,MAX_PATH-(slash+1-path),L"HP2VR-hook.txt");
  file=CreateFileW(path,GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_ALWAYS,0,nullptr);if(file==INVALID_HANDLE_VALUE)return;
 }
 char line[512];va_list a;va_start(a,f);int len=vsnprintf(line,sizeof(line)-2,f,a);va_end(a);
 if(len<0)return;if(len>int(sizeof(line))-3)len=sizeof(line)-3;line[len++]='\r';line[len++]='\n';DWORD w;WriteFile(file,line,len,&w,nullptr);
}
// A resource for the trace: its address (last 5 hex digits) and, for a 2D texture, size, format and samples.
static const char* desc(ID3D11Resource* r,char* out){
 if(!r){strcpy(out,"-");return out;}
 D3D11_RESOURCE_DIMENSION dim;r->GetType(&dim);
 if(dim!=D3D11_RESOURCE_DIMENSION_TEXTURE2D){sprintf(out,"%05llx(dim%d)",(unsigned long long)r&0xfffff,int(dim));return out;}
 D3D11_TEXTURE2D_DESC d;((ID3D11Texture2D*)r)->GetDesc(&d);
 sprintf(out,"%05llx(%ux%u f%u s%u b%x)",(unsigned long long)r&0xfffff,d.Width,d.Height,d.Format,d.SampleDesc.Count,d.BindFlags);return out;
}static bool hookContext(ID3D11DeviceContext* c);static bool contextHooked;

static void dropShared(){
 if(km)km->Release();if(shared)shared->Release();if(sharedHandle)CloseHandle(sharedHandle);if(resolved)resolved->Release();
 km=nullptr;shared=nullptr;sharedHandle=nullptr;resolved=nullptr;
}
// Runs on the game's render thread, right before its Present.
static bool share(IDXGISwapChain* s){
 ID3D11Texture2D* bb=nullptr;
 if(!hdr||!hdr->window)return false;
 // Only the game window's swap chain: the renderer also presents small helper swap chains.
 DXGI_SWAP_CHAIN_DESC sd;
 if(FAILED(s->GetDesc(&sd))||GetAncestor(sd.OutputWindow,GA_ROOT)!=(HWND)hdr->window)return false;
 if(repeat)return true;
 if(FAILED(s->GetBuffer(0,__uuidof(ID3D11Texture2D),(void**)&bb)))return true;
 D3D11_TEXTURE2D_DESC d;bb->GetDesc(&d);
 // A back buffer that already failed is not retried every frame.
 if(hdr->failHr&&hdr->failWidth==d.Width&&hdr->failHeight==d.Height&&hdr->failFormat==UINT(d.Format)){bb->Release();return true;}
 ID3D11Device* owner=nullptr;bb->GetDevice(&owner);
 if(owner!=dev){dropShared();if(ctx)ctx->Release();if(dev)dev->Release();dev=owner;dev->GetImmediateContext(&ctx);owner=nullptr;}
 if(owner)owner->Release();
 if(!stereoFrame||!eye.w)pickEyes(d.Width,d.Height);
 // Room for two eye pictures side by side, or one back buffer.
 static UINT sharedW,sharedH;const UINT needW=2*eye.w>d.Width?2*eye.w:d.Width,needH=eye.h>d.Height?eye.h:d.Height;
 if(!shared||hdr->width!=d.Width||hdr->height!=d.Height||hdr->format!=UINT(d.Format)||sharedW!=needW||sharedH!=needH){
  dropShared();
  D3D11_TEXTURE2D_DESC t=d;t.Width=needW;t.Height=needH;t.SampleDesc.Count=1;t.SampleDesc.Quality=0;t.Usage=D3D11_USAGE_DEFAULT;t.CPUAccessFlags=0;
  t.MipLevels=t.ArraySize=1;t.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
  t.MiscFlags=D3D11_RESOURCE_MISC_SHARED_NTHANDLE|D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;
  IDXGIResource1* r=nullptr;wchar_t name[64];LONG g=hdr->generation+1;sharedTexName(name,64,GetCurrentProcessId(),g);
  HRESULT hr=dev->CreateTexture2D(&t,nullptr,&shared);
  if(SUCCEEDED(hr))hr=shared->QueryInterface(__uuidof(IDXGIResource1),(void**)&r);
  if(SUCCEEDED(hr))hr=r->CreateSharedHandle(nullptr,DXGI_SHARED_RESOURCE_READ|DXGI_SHARED_RESOURCE_WRITE,name,&sharedHandle);
  if(SUCCEEDED(hr))hr=shared->QueryInterface(__uuidof(IDXGIKeyedMutex),(void**)&km);
  if(SUCCEEDED(hr)&&d.SampleDesc.Count>1){
   D3D11_TEXTURE2D_DESC m=d;m.SampleDesc.Count=1;m.SampleDesc.Quality=0;m.MiscFlags=0;m.BindFlags=D3D11_BIND_SHADER_RESOURCE;
   m.Usage=D3D11_USAGE_DEFAULT;m.CPUAccessFlags=0;m.MipLevels=m.ArraySize=1;
   hr=dev->CreateTexture2D(&m,nullptr,&resolved);
  }
  if(SUCCEEDED(hr)){
   hdr->failHr=0;hdr->width=d.Width;hdr->height=d.Height;hdr->format=d.Format;sharedW=needW;sharedH=needH;InterlockedExchange(&hdr->generation,g);
  }else if(!askFailed&&(eye.w!=d.Width||eye.h!=d.Height)){
   dropShared();askFailed=true;  // the next present tries the back buffer's size
  }else{
   dropShared();hdr->failWidth=d.Width;hdr->failHeight=d.Height;hdr->failFormat=d.Format;hdr->failHr=hr;
  }
  if(r)r->Release();
  if(!shared){bb->Release();return true;}
 }
 ID3D11Texture2D* src=bb;
 if(resolved){ctx->ResolveSubresource(resolved,0,bb,0,d.Format);src=resolved;}
 // Full frames: the last pass drew both eyes into copies of the back buffer.
 ID3D11Texture2D *left=stereoFrame?eyeOf(bb,0):nullptr,*right=left?eyeOf(bb,1):nullptr;
 {char a[80];void** v=ctx?*(void***)ctx:nullptr;trace("present bb %s eyes %s %ux%u world %d resolved %d; draws since world %ld (other context %ld %p, off %ld) vtable %p",
  desc(bb,a),right?"yes":"no",eye.w,eye.h,int(worldDrawn()),int(resolved!=nullptr),drawsSeen,drawsOther,otherCtx,drawsOff,(void*)v);drawsSeen=drawsOther=drawsOff=0;}
 if(tracing){tracing=false;traced++;}
 // Only frames that drew the world count: a menu or a loading screen has no world, so no right eye, and that is fine.
 if(stereoFrame&&worldDrawn()&&!right&&++missedRight>=30)InterlockedExchange(&hdr->pairFail,1);  // HP2VR.exe falls back
 if(right)missedRight=0;
 if(right&&resolved)right=nullptr;  // shortcut: a multisampled back buffer is never seen with this renderer; one eye then
 // Skip a copy rather than stall the game when HP2VR.exe is still reading the previous frame.
 if(km&&km->AcquireSync(0,0)==S_OK){
  ctx->CopySubresourceRegion(shared,0,0,0,0,right?left:src,0,nullptr);
  if(right)ctx->CopySubresourceRegion(shared,0,eye.w,0,0,right,0,nullptr);
  hdr->eyes=right?2:1;hdr->tag=right?frameTag:-1;hdr->made=eye;
  km->ReleaseSync(0);
  InterlockedIncrement(&hdr->count);
 }
 bb->Release();
 return true;
}
static HRESULT STDMETHODCALLTYPE hookPresent(IDXGISwapChain* s,UINT sync,UINT flags){
 own=true;bool game=!(flags&DXGI_PRESENT_TEST)&&share(s);own=false;if(game)stereoOff();
 if(game&&repeat)return S_OK;
 HRESULT hr=origPresent(s,sync,flags);
 if(game&&contextHooked)ensureContext();
 return hr;
}
static HRESULT STDMETHODCALLTYPE hookPresent1(IDXGISwapChain1* s,UINT sync,UINT flags,const DXGI_PRESENT_PARAMETERS* p){
 own=true;bool game=!(flags&DXGI_PRESENT_TEST)&&share(s);own=false;if(game)stereoOff();
 if(game&&repeat)return S_OK;
 HRESULT hr=origPresent1(s,sync,flags,p);
 if(game&&contextHooked)ensureContext();
 return hr;
}
static bool patch(void** slot,void* fn,void** orig){
 DWORD old;if(!VirtualProtect(slot,sizeof(void*),PAGE_EXECUTE_READWRITE,&old))return false;
 *orig=*slot;*slot=fn;VirtualProtect(slot,sizeof(void*),old,&old);return true;
}

// ---- Full frames ----
struct FVector{float X,Y,Z;};
struct FRotator{int Pitch,Yaw,Roll;};
typedef void(*DrawFn)(void*,void*,int,unsigned char*,int*,int);
typedef void*(*MasterFrameFn)(void*,void*,FVector,FRotator,void*,int);
typedef void(*DrawWorldFn)(void*,void*);
static DrawFn origDraw;static MasterFrameFn origMasterFrame;static DrawWorldFn origDrawWorld;
// The view from VRLink: head centre, facing, half the eye distance (UU), the game's FOV (degrees), the frame id.
static struct{FVector at;FRotator facing;float shift,fov;int id;ULONGLONG time;bool on;}view;
static SOCKET viewSock=INVALID_SOCKET;
static bool frameSet,worldSeen;
static float eyeDist;  // UU from the left eye (the game's camera) to the right eye

// "VIEW x y z pitch yaw roll shift fov id" turns full frames on, anything else off. Returns false for a bad packet.
static bool parseView(const char* s){
 FVector a;FRotator r;float shift,fov;int id;
 if(strncmp(s,"VIEW ",5))return false;
 if(sscanf(s+5,"%f %f %f %d %d %d %f %f %d",&a.X,&a.Y,&a.Z,&r.Pitch,&r.Yaw,&r.Roll,&shift,&fov,&id)!=9||!(shift>0&&shift<20)||!(fov>10&&fov<170)){view.on=false;return true;}
 view.at=a;view.facing=r;view.shift=shift;view.fov=fov;view.id=id&255;view.time=GetTickCount64();view.on=true;return true;
}
static void pollView(){
 char buf[256];sockaddr_in from;int n,len=sizeof(from);
 while(viewSock!=INVALID_SOCKET&&(n=recvfrom(viewSock,buf,sizeof(buf)-1,0,(sockaddr*)&from,&len))>0){
  buf[n]=0;len=sizeof(from);
  if(from.sin_addr.s_addr==htonl(INADDR_LOOPBACK))parseView(buf);
 }
}
// The head's right axis (UnrealScript GetAxes Y) for an engine rotator.
static void rightAxis(const FRotator& r,float out[3]){
 const double k=3.14159265358979/32768;
 double SP=sin(r.Pitch*k),CP=cos(r.Pitch*k),SY=sin(r.Yaw*k),CY=cos(r.Yaw*k),SR=sin(r.Roll*k),CR=cos(r.Roll*k);
 out[0]=float(SR*SP*CY-CR*SY);out[1]=float(SR*SP*SY+CR*CY);out[2]=float(-SR*CP);
}
static void* hookMasterFrame(void* self,void* viewport,FVector at,FRotator facing,void* bounds,int extra){
 // The first master frame of a frame is the player's view (portals come later, from the canvas): the left eye.
 if(stereoFrame&&!frameSet){
  frameSet=true;
  // VRLink puts the game camera on the eye (same rotation as the view) in the same tick as the hands, so when the
  // rotations match the camera's own position is used: the VIEW packet could be a tick older or newer, which made the
  // hands jump ahead and back while walking or turning (user). Aiming turns the camera to the wand: then VIEW is used.
  // The rotation check of the first try failed whenever VIEW was a tick old while turning or walking, so those frames
  // fell back to the old VIEW: the hands (placed this tick) jumped ahead and back (user's video, 2026-12-19). VRLink
  // now keeps the camera on the eye while aiming too, so a camera within 40 UU of VIEW is the view: its position and
  // rotation are used. Scenes move the camera away (the script's own camera): VIEW is used then.
  FVector c=view.at;FRotator f=view.facing;
  float dx=at.X-view.at.X,dy=at.Y-view.at.Y,dz=at.Z-view.at.Z;bool close=dx*dx+dy*dy+dz*dz<40*40;
  if(close){c=at;f=facing;}
  {static long frames,apart,engine;static int lines;frames++;if(close)engine++;if(close&&dx*dx+dy*dy+dz*dz>0.25f)apart++;
   if(frames%1200==0&&lines<10){lines++;bool was=tracing;tracing=true;
    trace("view check: %ld frames, %ld from the game camera, %ld of them apart from VIEW by over 0.5 UU",frames,engine,apart);tracing=was;}}
  float r[3];rightAxis(f,r);float s=-view.shift;
  at.X=c.X+r[0]*s;at.Y=c.Y+r[1]*s;at.Z=c.Z+r[2]*s;facing=f;
 }
 return origMasterFrame(self,viewport,at,facing,bounds,extra);
}
// HUD region: about 35 degrees each side and 28 up and down from the view's centre, 4:3 like the game's own layout
// (29/23 first: the user found the HUD small, far and blurry). It sits 1.5 m away: each eye's copy is moved sideways by
// half the disparity of a point at that distance (left eye right, right eye left), instead of at infinity.
// shortcut: fixed size and distance; make them settings if the HUD sits wrong on some headsets.
// 35/28 degrees put health and beans too far left and up (user, with readable text after the canvas inset): 27/21 now.
const double hudTanX=.50,hudTanY=.375,hudMeters=1.5;
inline void hudRegion(int sx,int sy,float fov,int& nx,int& ny){
 double widen=fmax(1.,double(sx)/sy*.75),tx=tan(fov*3.14159265358979/360)*widen,ty=tx*sy/sx;
 nx=int(sx*fmin(1.,hudTanX/tx));ny=int(sy*fmin(1.,hudTanY/ty));
}
// Pixels between the eyes' copies of the HUD (eye distance 2*shift UU, 60 UU a metre).
inline float hudDisparity(int sx,int sy,float fov,float shift){
 double widen=fmax(1.,double(sx)/sy*.75),tx=tan(fov*3.14159265358979/360)*widen;
 return float(sx*(2*shift/60/hudMeters)/(2*tx));
}
// Proj as the renderer stores it (16 floats), moved for an eye d UU to the right: a point x becomes x - d. Where the
// perspective column (w = z: 0 0 1 0) sits says how the shader reads it; anything else (flat, orthographic) is left alone.
static void shiftProj(float* m,float d){
 if(m[12]==0&&m[13]==0&&m[14]==1&&m[15]==0)for(int j=0;j<4;j++)m[j*4+3]-=d*m[j*4];
 else if(m[3]==0&&m[7]==0&&m[11]==1&&m[15]==0)for(int j=0;j<4;j++)m[12+j]-=d*m[j];
}

// ---- The eyes: every draw twice, into copies of the game's targets ----
// ID3D11DeviceContext vtable slots (d3d11.h order; hooktest checks each one fires).
enum{vtDrawIndexed=12,vtDraw=13,vtMap=14,vtUnmap=15,vtDrawIndexedInstanced=20,vtDrawInstanced=21,vtUpdateSubresource=48,
     vtCopySubresourceRegion=46,vtCopyResource=47,vtClearRTV=50,vtClearDSV=53,vtResolve=57,vtUpdateSubresource1=116};
typedef void(STDMETHODCALLTYPE* DrawIndexedC)(ID3D11DeviceContext*,UINT,UINT,INT);
typedef void(STDMETHODCALLTYPE* DrawC)(ID3D11DeviceContext*,UINT,UINT);
typedef void(STDMETHODCALLTYPE* DrawIndexedInstC)(ID3D11DeviceContext*,UINT,UINT,UINT,INT,UINT);
typedef void(STDMETHODCALLTYPE* DrawInstC)(ID3D11DeviceContext*,UINT,UINT,UINT,UINT);
typedef HRESULT(STDMETHODCALLTYPE* MapC)(ID3D11DeviceContext*,ID3D11Resource*,UINT,D3D11_MAP,UINT,D3D11_MAPPED_SUBRESOURCE*);
typedef void(STDMETHODCALLTYPE* UnmapC)(ID3D11DeviceContext*,ID3D11Resource*,UINT);
typedef void(STDMETHODCALLTYPE* UpdateC)(ID3D11DeviceContext*,ID3D11Resource*,UINT,const D3D11_BOX*,const void*,UINT,UINT);
typedef void(STDMETHODCALLTYPE* Update1C)(ID3D11DeviceContext*,ID3D11Resource*,UINT,const D3D11_BOX*,const void*,UINT,UINT,UINT);
typedef void(STDMETHODCALLTYPE* ClearRTVC)(ID3D11DeviceContext*,ID3D11RenderTargetView*,const FLOAT[4]);
typedef void(STDMETHODCALLTYPE* CopyRegionC)(ID3D11DeviceContext*,ID3D11Resource*,UINT,UINT,UINT,UINT,ID3D11Resource*,UINT,const D3D11_BOX*);
typedef void(STDMETHODCALLTYPE* CopyC)(ID3D11DeviceContext*,ID3D11Resource*,ID3D11Resource*);
typedef void(STDMETHODCALLTYPE* ResolveC)(ID3D11DeviceContext*,ID3D11Resource*,UINT,ID3D11Resource*,UINT,DXGI_FORMAT);
typedef void(STDMETHODCALLTYPE* ClearDSVC)(ID3D11DeviceContext*,ID3D11DepthStencilView*,UINT,FLOAT,UINT8);
// The context's own vtable lives inside the context, and the runtime rewrites it while the game runs (thousands of times
// a minute in HP2VR-hook.txt, sometimes in the middle of a frame), which wiped hooks written into it. So the context is
// pointed at a table of ours instead (the runtime's entries, with the hooks in a few slots), and each hook goes on to
// whatever the runtime's own table holds at that moment. 152 entries cover ID3D11DeviceContext4.
// Every other entry is a thunk that jumps through the runtime's table at call time, never a copy: a copy went stale when
// the runtime switched its functions, and the game's device hung loading a map (DX11: Device hung, in PaintProgress).
struct Swap{ID3D11DeviceContext* c;void** rt;void* table[152];unsigned char* thunks;};static Swap swaps[4];
static void* orig(ID3D11DeviceContext* c,int i){
 for(auto& s:swaps)if(s.c==c)return s.rt[i];
 return (*(void***)c)[i];  // a context never hooked: its own table holds the runtime's function
}
#define oDrawIndexed(c,...) ((DrawIndexedC)orig(c,vtDrawIndexed))(c,__VA_ARGS__)
#define oDraw(c,...) ((DrawC)orig(c,vtDraw))(c,__VA_ARGS__)
#define oDrawIndexedInst(c,...) ((DrawIndexedInstC)orig(c,vtDrawIndexedInstanced))(c,__VA_ARGS__)
#define oDrawInst(c,...) ((DrawInstC)orig(c,vtDrawInstanced))(c,__VA_ARGS__)
#define oMap(c,...) ((MapC)orig(c,vtMap))(c,__VA_ARGS__)
#define oUnmap(c,...) ((UnmapC)orig(c,vtUnmap))(c,__VA_ARGS__)
#define oUpdate(c,...) ((UpdateC)orig(c,vtUpdateSubresource))(c,__VA_ARGS__)
#define oUpdate1(c,...) ((Update1C)orig(c,vtUpdateSubresource1))(c,__VA_ARGS__)
#define oClearRTV(c,...) ((ClearRTVC)orig(c,vtClearRTV))(c,__VA_ARGS__)
#define oClearDSV(c,...) ((ClearDSVC)orig(c,vtClearDSV))(c,__VA_ARGS__)
#define oCopyRegion(c,...) ((CopyRegionC)orig(c,vtCopySubresourceRegion))(c,__VA_ARGS__)
#define oCopy(c,...) ((CopyC)orig(c,vtCopyResource))(c,__VA_ARGS__)
#define oResolve(c,...) ((ResolveC)orig(c,vtResolve))(c,__VA_ARGS__)
static LONG contextCalls;  // for the tests: hooked context calls seen

// stWorld: inside URender::DrawWorld (draws moved for the right eye); stAfter: the HUD and the renderer's last pass.
enum{stOff,stWorld,stAfter};static int stage;static unsigned frameNo;
// A copy of one of the game's window-sized textures for eye e (0 left), as big as the eye's picture; written: the frame
// that last drew into it. used: the frame that last asked for it (a mirror in use this frame is never recycled).
// w, h, f: the game's texture.
struct Mirror{ID3D11Resource* src;int e;ID3D11Texture2D* tex;ID3D11RenderTargetView* rtv;ID3D11DepthStencilView* dsv;
              ID3D11ShaderResourceView* srv;unsigned written,used;UINT w,h;DXGI_FORMAT f;};
static Mirror mirrors[16];
static ID3D11Resource* mainRT;  // the world's target (raw: the renderer keeps it alive)
// cbuffer b0 (FrameVariables, Proj first): its last contents as the renderer wrote them, and the right eye's copy.
static ID3D11Buffer *frameCB,*rightCB;static unsigned char cbData[1024];static UINT cbSize;static bool cbValid,cbDirty;
static void* cbMapped;static float rightFor;
// What part of the eye distance the right eye's draws are moved by: 1 the world, 0 the sky (infinitely far), and for a
// light's corona its drawn depth over the light's real one.
static float eyeScale=1;

static bool sameTex(ID3D11Resource* r,Mirror& m){
 D3D11_RESOURCE_DIMENSION dim;r->GetType(&dim);if(dim!=D3D11_RESOURCE_DIMENSION_TEXTURE2D)return false;
 D3D11_TEXTURE2D_DESC d;((ID3D11Texture2D*)r)->GetDesc(&d);return d.Width==m.w&&d.Height==m.h&&d.Format==m.f;
}
static Mirror* findMirror(ID3D11Resource* r,int e){
 if(r)for(auto& m:mirrors)if(m.src==r&&m.e==e&&m.tex&&sameTex(r,m)){m.used=frameNo;return &m;}
 return nullptr;
}
static void dropMirror(Mirror& m){
 if(m.rtv)m.rtv->Release();if(m.dsv)m.dsv->Release();if(m.srv)m.srv->Release();if(m.tex)m.tex->Release();m=Mirror{};
}
// The eye pictures for the next frame: what HP2VR.exe asked for, or the whole picture at the back buffer's size (w x h).
static void pickEyes(UINT w,UINT h){
 EyePictures a=hdr->ask;bool ok=a.w>=64&&a.h>=64&&a.w<=8192&&a.h<=8192;
 // The last test keeps the stretched viewport inside Direct3D's limit (32767).
 for(auto& b:a.box)ok=ok&&b[0]>=0&&b[1]>=0&&b[2]<=1&&b[3]<=1&&b[2]>b[0]&&b[3]>b[1]&&a.w/(b[2]-b[0])<16000&&a.h/(b[3]-b[1])<16000;
 if(!ok)a={w,h,{{0,0,1,1},{0,0,1,1}}};else if(askFailed){a.w=w;a.h=h;}
 // Copies of another size, or of textures the game no longer draws to, would only hold video memory.
 for(auto& m:mirrors)if(m.tex&&(a.w!=eye.w||a.h!=eye.h||frameNo-m.used>600))dropMirror(m);
 eye=a;
}
static Mirror* makeMirror(ID3D11Resource* r,int e){
 if(Mirror* m=findMirror(r,e))return m;
 if(!r||!dev)return nullptr;
 D3D11_RESOURCE_DIMENSION dim;r->GetType(&dim);if(dim!=D3D11_RESOURCE_DIMENSION_TEXTURE2D)return nullptr;
 // A free slot, or the one unused longest (textures of an old window size).
 Mirror* slot=nullptr;
 for(auto& m:mirrors){if(!m.tex){slot=&m;break;}if(m.used!=frameNo&&(!slot||m.used<slot->used))slot=&m;}
 if(!slot)return nullptr;
 dropMirror(*slot);
 D3D11_TEXTURE2D_DESC d;((ID3D11Texture2D*)r)->GetDesc(&d);
 D3D11_TEXTURE2D_DESC c=d;c.Width=eye.w;c.Height=eye.h;c.Usage=D3D11_USAGE_DEFAULT;c.CPUAccessFlags=0;c.MiscFlags=0;
 if(FAILED(dev->CreateTexture2D(&c,nullptr,&slot->tex))){askFailed=true;return nullptr;}
 slot->src=r;slot->e=e;slot->w=d.Width;slot->h=d.Height;slot->f=d.Format;slot->written=0;slot->used=frameNo;
 return slot;
}
static ID3D11RenderTargetView* mirrorRTV(Mirror* m,ID3D11RenderTargetView* v){
 if(!m->rtv){D3D11_RENDER_TARGET_VIEW_DESC d;v->GetDesc(&d);dev->CreateRenderTargetView(m->tex,&d,&m->rtv);}
 return m->rtv;
}
static ID3D11DepthStencilView* mirrorDSV(Mirror* m,ID3D11DepthStencilView* v){
 if(!m->dsv){D3D11_DEPTH_STENCIL_VIEW_DESC d;v->GetDesc(&d);dev->CreateDepthStencilView(m->tex,&d,&m->dsv);}
 return m->dsv;
}
static ID3D11ShaderResourceView* mirrorSRV(Mirror* m,ID3D11ShaderResourceView* v){
 if(!m->srv){D3D11_SHADER_RESOURCE_VIEW_DESC d;v->GetDesc(&d);dev->CreateShaderResourceView(m->tex,&d,&m->srv);}
 return m->srv;
}
// Eye e's copy of a texture, when it was drawn into this frame.
static Mirror* drawnMirror(ID3D11Resource* r,int e){Mirror* m=findMirror(r,e);return m&&m->written==frameNo?m:nullptr;}
static ID3D11Texture2D* eyeOf(ID3D11Resource* r,int e){Mirror* m=drawnMirror(r,e);return m?m->tex:nullptr;}
// A viewport of the game's w x h target, moved and stretched so that the part b of the wide picture fills the eye's.
static D3D11_VIEWPORT eyeViewport(D3D11_VIEWPORT v,UINT w,UINT h,const float* b){
 const float sx=eye.w/(w*(b[2]-b[0])),sy=eye.h/(h*(b[3]-b[1]));
 v.TopLeftX=(v.TopLeftX-b[0]*w)*sx;v.TopLeftY=(v.TopLeftY-b[1]*h)*sy;v.Width*=sx;v.Height*=sy;return v;
}
// The renderer cuts text with a clip rectangle in the game's own pixels: move it along when viewport v becomes e.
static D3D11_RECT movedClip(D3D11_RECT r,const D3D11_VIEWPORT& v,const D3D11_VIEWPORT& e){
 auto x=[&](LONG p){return lroundf(fmaxf(0,e.TopLeftX+(p-v.TopLeftX)*e.Width/v.Width));};
 auto y=[&](LONG p){return lroundf(fmaxf(0,e.TopLeftY+(p-v.TopLeftY)*e.Height/v.Height));};
 return {x(r.left),y(r.top),x(r.right),y(r.bottom)};
}
// The window shows the left eye's picture enlarged until it fills it, with its proportions and, where it can, its centre kept.
static D3D11_VIEWPORT windowViewport(D3D11_VIEWPORT v){
 const float* b=eye.box[0];const float dx=b[2]-b[0],dy=b[3]-b[1],s=1/fminf(dx,dy),w=s*dx*v.Width,h=s*dy*v.Height;
 v.TopLeftX+=fmaxf(v.Width-w,fminf(0,v.Width*(.5f-s*(.5f-b[0]))));
 v.TopLeftY+=fmaxf(v.Height-h,fminf(0,v.Height*(.5f-s*(.5f-b[1]))));
 v.Width=w;v.Height=h;return v;
}
// The renderer may have written b0 before it was known: read it back once (one wait for the GPU).
static void readCB(){
 D3D11_BUFFER_DESC d;frameCB->GetDesc(&d);if(d.ByteWidth>sizeof(cbData)||d.ByteWidth<64)return;
 cbSize=d.ByteWidth;d.Usage=D3D11_USAGE_STAGING;d.BindFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;d.MiscFlags=0;
 ID3D11Buffer* st=nullptr;if(FAILED(dev->CreateBuffer(&d,nullptr,&st)))return;
 oCopy(ctx,st,frameCB);D3D11_MAPPED_SUBRESOURCE m;
 if(SUCCEEDED(oMap(ctx,st,0,D3D11_MAP_READ,0,&m))){memcpy(cbData,m.pData,cbSize);oUnmap(ctx,st,0);cbValid=cbDirty=true;}
 st->Release();
}
// The right eye's b0: the renderer's, with Proj moved by the eye distance.
static bool rightReady(ID3D11DeviceContext* c){
 if(!cbValid)return false;
 if(!rightCB){D3D11_BUFFER_DESC d;frameCB->GetDesc(&d);d.Usage=D3D11_USAGE_DEFAULT;d.CPUAccessFlags=0;d.MiscFlags=0;
  if(FAILED(dev->CreateBuffer(&d,nullptr,&rightCB)))return false;cbDirty=true;}
 const float move=eyeDist*eyeScale;
 if(cbDirty||rightFor!=move){
  unsigned char t[sizeof(cbData)];memcpy(t,cbData,cbSize);shiftProj((float*)t,move);
  oUpdate(c,rightCB,0,nullptr,t,0,0);cbDirty=false;rightFor=move;
 }
 return true;
}
// URender::DrawWorld begins: both eyes start cleared, as the renderer has just cleared the game's own targets.
static float clearColor[4];  // the colour it used
static bool ensureContext();
// Hogwarts_Sky faces in Textures/SkyBox.utx (Grounds_hub). The sky camera is
// inside a small cube. Shift neither eye relative to it: the hills are at infinity.
// Identify the six faces by adjacent equal texels in the first row, independent
// of channel order and palette expansion. Columns are mip 0 and mip 1.
// shortcut: hookSceneNode now finds every sky by its zone; remove this texture match once that is confirmed in a headset.
static bool skyRow(const void* data,UINT width){
 static const unsigned long long faces[][2]={
  {0x780c200144a00330ULL,0xadd390abfc6d0401ULL},{0x0801e00804814000ULL,0x778ede18158813e0ULL},
  {0x007f81e104246380ULL,0x45e60418c79cc447ULL},{0x08404820679f9ff0ULL,0xfff314a2afecffffULL},
  {0x180825e1020042c0ULL,0xa192258c6038188aULL},{0x38004fe4c0816248ULL,0x39e08bffea578c4cULL}
 };
 auto p=(const unsigned char*)data;unsigned long long bits=0;
 for(int i=0;i<64;i++)if(!memcmp(p+4*i,p+4*i+4,3))bits|=1ULL<<i;
 for(auto& face:faces)if(bits==face[width==128])return true;
 return false;
}
static const GUID skyKey={0x8897ca34,0xd6ff,0x48f3,{0x92,0x17,0x63,0xaa,0x54,0x2e,0x91,0x50}};
static bool skyCandidate(ID3D11Resource* r,D3D11_TEXTURE2D_DESC& d){
 D3D11_RESOURCE_DIMENSION dim;r->GetType(&dim);
 if(dim!=D3D11_RESOURCE_DIMENSION_TEXTURE2D)return false;
 ((ID3D11Texture2D*)r)->GetDesc(&d);
 return d.Width==d.Height&&(d.Width==256||d.Width==128)&&d.SampleDesc.Count==1&&
  (d.Format==DXGI_FORMAT_R8G8B8A8_UNORM||d.Format==DXGI_FORMAT_B8G8R8A8_UNORM||
   d.Format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB||d.Format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB);
}
static void markSky(ID3D11Resource* r,const void* data,UINT width){
 BOOL sky=skyRow(data,width);
 r->SetPrivateData(skyKey,sizeof(sky),&sky);
}
static void skyUpload(ID3D11Resource* r,UINT sub,const D3D11_BOX* box,const void* data,UINT pitch){
 if(!r||sub||!data||pitch<65*4||(box&&(box->left||box->top||box->right<65)))return;
 D3D11_TEXTURE2D_DESC d;
 if(skyCandidate(r,d))markSky(r,data,d.Width);
}
// Textures already loaded before the hook need one small asynchronous sample.
// Never stall a frame waiting for a GPU readback.
struct SkyProbe{ID3D11Resource* src;ID3D11Texture2D* row;UINT width;};
static SkyProbe probes[16];
static void finishSkyProbes(){
 for(auto& p:probes)if(p.src){
  D3D11_MAPPED_SUBRESOURCE m;
  HRESULT hr=oMap(ctx,p.row,0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&m);
  if(hr==DXGI_ERROR_WAS_STILL_DRAWING)continue;
  if(SUCCEEDED(hr)){
   BOOL known;UINT size=sizeof(known);
   if(FAILED(p.src->GetPrivateData(skyKey,&size,&known)))markSky(p.src,m.pData,p.width);
   oUnmap(ctx,p.row,0);
  }
  p.src->Release();p.row->Release();p={};
 }
}
static bool skyTexture(ID3D11Resource* r){
 D3D11_TEXTURE2D_DESC d;if(!skyCandidate(r,d))return false;
 BOOL sky;UINT size=sizeof(sky);
 if(SUCCEEDED(r->GetPrivateData(skyKey,&size,&sky)))return sky!=FALSE;
 SkyProbe* slot=nullptr;
 for(auto& p:probes){if(p.src==r)return false;if(!p.src)slot=&p;}
 if(!slot)return false;
 D3D11_TEXTURE2D_DESC row={65,1,1,1,d.Format,{1,0},D3D11_USAGE_STAGING,0,D3D11_CPU_ACCESS_READ};
 if(FAILED(dev->CreateTexture2D(&row,nullptr,&slot->row)))return false;
 r->AddRef();slot->src=r;slot->width=d.Width;
 D3D11_BOX box={0,0,0,65,1,1};oCopyRegion(ctx,slot->row,0,0,0,0,r,0,&box);
 return false;
}
static void worldBegin(){
 eyeScale=1;finishSkyProbes();
 bool was=ctx&&(*(void***)ctx)[13]==(void*)hkDraw;  // our table still in place
 ensureContext();
 trace("hooks were %s at world begin (rehooked %ld times so far)",was?"in place":"gone",repatches);
 ID3D11RenderTargetView* rtv=nullptr;ID3D11DepthStencilView* dsv=nullptr;ctx->OMGetRenderTargets(1,&rtv,&dsv);
 ID3D11Resource *rt=nullptr,*ds=nullptr;if(rtv)rtv->GetResource(&rt);if(dsv)dsv->GetResource(&ds);
 bool ok=rt!=nullptr;
 for(int e=0;e<2&&ok;e++){
  Mirror *a=makeMirror(rt,e),*b=ds?makeMirror(ds,e):nullptr;
  ok=a&&mirrorRTV(a,rtv)&&(!ds||(b&&mirrorDSV(b,dsv)));if(!ok)break;
  oClearRTV(ctx,a->rtv,clearColor);a->written=frameNo;
  if(b){oClearDSV(ctx,b->dsv,D3D11_CLEAR_DEPTH,1,0);b->written=frameNo;}
 }
 mainRT=ok?rt:nullptr;
 if(ok){
  ID3D11Buffer* cb=nullptr;ctx->VSGetConstantBuffers(0,1,&cb);
  if(cb!=frameCB){frameCB=cb;cbValid=false;if(rightCB)rightCB->Release();rightCB=nullptr;}
  if(cb)cb->Release();
  if(frameCB&&!cbValid)readCB();
  stage=stWorld;
 }
 {char x[80],y[80];trace("world begin rt %s ds %s eyes %d (%ux%u, left %g %g %g %g) cb %05llx valid %d size %u proj %g %g %g %g | %g %g %g %g",desc(rt,x),desc(ds,y),
  int(ok),eye.w,eye.h,eye.box[0][0],eye.box[0][1],eye.box[0][2],eye.box[0][3],
  (unsigned long long)frameCB&0xfffff,int(cbValid),cbSize,((float*)cbData)[0],((float*)cbData)[3],((float*)cbData)[11],((float*)cbData)[14],
  ((float*)cbData)[12],((float*)cbData)[13],((float*)cbData)[15],((float*)cbData)[5]);
  void** v=*(void***)ctx;trace("context %p vtable %p hooked %d; draws since last present %ld (other context %ld %p, off %ld)",(void*)ctx,(void*)v,
   v[13]==(void*)hkDraw,drawsSeen,drawsOther,otherCtx,drawsOff);drawsSeen=drawsOther=drawsOff=0;}
 if(rtv)rtv->Release();if(dsv)dsv->Release();if(rt)rt->Release();if(ds)ds->Release();
}
// ICBINDx11 batches triangles. When a mesh is last in draw order, the switch to the HUD
// can unmap and draw its indices just AFTER DrawWorld. Keep that one batch in stereo.
// The context owns the bound buffer. Only compare its identity, never dereference it.
static ID3D11Resource* tailIndices;
static bool tailUnmapped;
static void worldEnd(){
 stage=stAfter;
 ID3D11Buffer* ib=nullptr;DXGI_FORMAT format;UINT offset;
 ctx->IAGetIndexBuffer(&ib,&format,&offset);
 tailIndices=ib;tailUnmapped=false;
 if(ib)ib->Release();
}
static bool pendingMesh(ID3D11DeviceContext* c,ID3D11ShaderResourceView* skin){
 if(!tailUnmapped||!skin)return false;
 ID3D11Buffer* ib=nullptr;DXGI_FORMAT format;UINT offset;
 c->IAGetIndexBuffer(&ib,&format,&offset);
 bool same=ib==tailIndices;if(ib)ib->Release();
 if(!same)return false;
 // MeshShader_Common.h has a 16-byte b4; TileShader_Common.h uses 64 bytes.
 ID3D11Buffer* vars=nullptr;c->VSGetConstantBuffers(4,1,&vars);
 if(!vars)return false;
 D3D11_BUFFER_DESC bd;vars->GetDesc(&bd);vars->Release();
 // The still-open world batch identifies the mesh regardless of its texture size.
 return bd.ByteWidth==16;
}
static void stereoOff(){stereoFrame=false;stage=stOff;tailIndices=nullptr;}
static bool worldDrawn(){return stage==stAfter;}
// Runs draw (the game's own call) once for each eye when it writes the world's target or reads an eye copy: in the world
// the right eye with the moved Proj, after it (HUD, last pass) unmoved. The game's own scene target is left undrawn (only
// its last pass read it); a draw to anything else, such as the window, still goes there too.
template<class F> static void stereoDraw(ID3D11DeviceContext* c,F draw,bool indexed=false){
 drawsSeen++;if(c!=ctx){drawsOther++;otherCtx=c;}else if(stage==stOff)drawsOff++;
 if(stage==stOff||c!=ctx||own){draw();return;}
 InterlockedIncrement(&contextCalls);
 ID3D11RenderTargetView* rts[8]={};ID3D11DepthStencilView* dsv=nullptr;c->OMGetRenderTargets(8,rts,&dsv);ID3D11RenderTargetView* rtv=rts[0];
 ID3D11Resource* rt=nullptr;if(rtv)rtv->GetResource(&rt);
 ID3D11ShaderResourceView* srv[2]={};c->PSGetShaderResources(0,2,srv);
 Mirror* sm[2][2]={};bool readsEye=false,sky=false;  // sm: [eye][slot]
 for(int i=0;i<2;i++)if(srv[i]){
  ID3D11Resource* r=nullptr;srv[i]->GetResource(&r);
  for(int e=0;e<2;e++)sm[e][i]=drawnMirror(r,e);
  if(!sm[0][i]||!sm[1][i])sm[0][i]=sm[1][i]=nullptr;else readsEye=true;
  if(i==0&&r&&stage==stWorld&&rt==mainRT&&!findMirror(r,1))sky=skyTexture(r);
  if(r)r->Release();
 }
 // The eyes' targets, both or none.
 ID3D11RenderTargetView* er[2]={};ID3D11DepthStencilView* ed[2]={};Mirror* m[2]={};
 bool both=rt&&(readsEye||findMirror(rt,0));
 {ID3D11Resource* dr=nullptr;if(both&&dsv)dsv->GetResource(&dr);
  for(int e=0;e<2&&both;e++){
   m[e]=makeMirror(rt,e);er[e]=m[e]?mirrorRTV(m[e],rtv):nullptr;
   if(dsv){Mirror* dm=makeMirror(dr,e);ed[e]=dm?mirrorDSV(dm,dsv):nullptr;}
   both=er[e]&&(!dsv||ed[e]);
  }
  if(dr)dr->Release();}
 bool world=stage==stWorld;
 if(stage==stAfter&&tailIndices){
  world=indexed&&rt==mainRT&&!readsEye&&pendingMesh(c,srv[0]);
  tailIndices=nullptr; // consume at most the first draw, even when the buffer is reused
  if(world){
   static bool logged=false;
   if(!logged){bool was=tracing;tracing=true;trace("Mesh stereo: kept delayed mesh at world depth (frame %u)",frameNo);tracing=was;logged=true;}
  }
 }
 static int worldDraws,worldDup,aniso[17];if(world){if(!worldDraws)worldDup=0;worldDraws++;if(both)worldDup++;}
 if(tracing&&world&&worldDraws==1){char x[80];trace("first world draw rt %s eyes %d",desc(rt,x),int(both));}
 // How the world's own textures are filtered: draws by the MaxAnisotropy of the sampler bound at t0 (0: a point sampler).
 if(tracing&&world){ID3D11SamplerState* s=nullptr;c->PSGetSamplers(0,1,&s);
  if(s){D3D11_SAMPLER_DESC d;s->GetDesc(&d);aniso[d.Filter!=D3D11_FILTER_ANISOTROPIC?0:d.MaxAnisotropy<16?d.MaxAnisotropy:16]++;s->Release();}}
 if(tracing&&!world){
  char x[80],y[80],z[80];ID3D11Resource *r0=nullptr,*r1=nullptr;if(srv[0])srv[0]->GetResource(&r0);if(srv[1])srv[1]->GetResource(&r1);
  if(worldDraws){trace("world end: %d draws, %d into the eyes",worldDraws,worldDup);
   for(int i=0;i<17;i++){if(aniso[i])trace("  %d draws with %dx anisotropic filtering",aniso[i],i);aniso[i]=0;}}
  trace("after draw rt %s t0 %s t1 %s eye %d %d eyes %d",desc(rt,x),desc(r0,y),desc(r1,z),sm[0][0]!=nullptr,sm[0][1]!=nullptr,int(both));
  if(r0)r0->Release();if(r1)r1->Release();
 }
 if(!world)worldDraws=worldDup=0;
 if(!both)draw();
 else{
  D3D11_VIEWPORT vp={};UINT n=1;c->RSGetViewports(&n,&vp);
  D3D11_RECT clip={};UINT clips=1;c->RSGetScissorRects(&clips,&clip);clips=clips&&vp.Width>0&&vp.Height>0;
  auto setView=[&](const D3D11_VIEWPORT& to){c->RSSetViewports(1,&to);if(clips){D3D11_RECT r=movedClip(clip,vp,to);c->RSSetScissorRects(1,&r);}};
  if(tracing&&!world&&clips){ID3D11RasterizerState* rs=nullptr;D3D11_RASTERIZER_DESC d={};c->RSGetState(&rs);if(rs){rs->GetDesc(&d);rs->Release();}
   trace("  clip %s %ld %ld %ld %ld",d.ScissorEnable?"on":"off",clip.left,clip.top,clip.right,clip.bottom);}
  // The HUD is not scaled: the canvas itself is narrowed to the HUD region (hookDrawWorld), so text keeps its size (scaling
  // the viewport made it unreadable, and pulled the world's coronas into the middle). Only moved for the 1.5 m parallax.
  const bool hud=!world&&!readsEye&&rt==mainRT&&vp.Width>=64&&vp.Height>=64;
  const float apart=hud?hudDisparity(int(vp.Width),int(vp.Height),view.fov,view.shift)/2/vp.Width:0;
  auto bindEye=[&](int e){  // the eye's copies in place of the textures the draw reads
   ID3D11ShaderResourceView* ms[2]={srv[0],srv[1]};
   for(int i=0;i<2;i++)if(sm[e][i])ms[i]=mirrorSRV(sm[e][i],srv[i]);
   c->PSSetShaderResources(0,2,ms);
  };
  static const float whole[4]={0,0,1,1};
  for(int e=0;e<2;e++){
   D3D11_VIEWPORT ev=eyeViewport(vp,m[e]->w,m[e]->h,readsEye?whole:eye.box[e]);
   ev.TopLeftX+=(e?-apart:apart)*ev.Width;
   c->OMSetRenderTargets(1,&er[e],ed[e]);setView(ev);
   if(readsEye)bindEye(e);
   ID3D11Buffer* vcb=nullptr;bool moved=false;
   if(e&&sky){static bool logged=false;if(!logged){bool was=tracing;tracing=true;trace("Hogwarts sky: zero disparity");tracing=was;logged=true;}}
   if(e&&world&&!sky){c->VSGetConstantBuffers(0,1,&vcb);if(vcb&&vcb==frameCB&&rightReady(c)){c->VSSetConstantBuffers(0,1,&rightCB);moved=true;}}
   draw();
   m[e]->written=frameNo;
   if(moved)c->VSSetConstantBuffers(0,1,&vcb);
   if(vcb)vcb->Release();
  }
  c->OMSetRenderTargets(8,rts,dsv);
  if(rt!=mainRT){
   setView(readsEye?windowViewport(vp):vp);if(readsEye)bindEye(0);
   draw();
  }
  c->RSSetViewports(n,&vp);if(clips)c->RSSetScissorRects(1,&clip);
  if(readsEye)c->PSSetShaderResources(0,2,srv);
 }
 for(auto v:rts)if(v)v->Release();if(dsv)dsv->Release();if(rt)rt->Release();for(auto s:srv)if(s)s->Release();
}
static void STDMETHODCALLTYPE hkDrawIndexed(ID3D11DeviceContext* c,UINT n,UINT first,INT base){stereoDraw(c,[&]{oDrawIndexed(c,n,first,base);},true);}
static void STDMETHODCALLTYPE hkDraw(ID3D11DeviceContext* c,UINT n,UINT first){stereoDraw(c,[&]{oDraw(c,n,first);});}
static void STDMETHODCALLTYPE hkDrawIndexedInst(ID3D11DeviceContext* c,UINT n,UINT inst,UINT first,INT base,UINT firstInst){
 stereoDraw(c,[&]{oDrawIndexedInst(c,n,inst,first,base,firstInst);});}
static void STDMETHODCALLTYPE hkDrawInst(ID3D11DeviceContext* c,UINT n,UINT inst,UINT first,UINT firstInst){
 stereoDraw(c,[&]{oDrawInst(c,n,inst,first,firstInst);});}
// b0's contents follow every write the renderer makes (Map/Unmap or UpdateSubresource).
static HRESULT STDMETHODCALLTYPE hkMap(ID3D11DeviceContext* c,ID3D11Resource* r,UINT sub,D3D11_MAP t,UINT f,D3D11_MAPPED_SUBRESOURCE* m){
 HRESULT hr=oMap(c,r,sub,t,f,m);
 // A new write since DrawWorld means these are already HUD indices.
 if(c==ctx&&stage==stAfter&&r==tailIndices&&SUCCEEDED(hr))tailIndices=nullptr;
 if(SUCCEEDED(hr)&&m&&r&&r==(ID3D11Resource*)frameCB&&t!=D3D11_MAP_READ)cbMapped=m->pData;
 return hr;
}
static void STDMETHODCALLTYPE hkUnmap(ID3D11DeviceContext* c,ID3D11Resource* r,UINT sub){
 if(c==ctx&&stage==stAfter&&tailIndices&&r==tailIndices)tailUnmapped=true;
 if(r&&r==(ID3D11Resource*)frameCB&&cbMapped){
  if(!cbSize){D3D11_BUFFER_DESC d;frameCB->GetDesc(&d);cbSize=d.ByteWidth<=sizeof(cbData)?d.ByteWidth:0;}
  if(cbSize){memcpy(cbData,cbMapped,cbSize);cbValid=cbDirty=true;}
  cbMapped=nullptr;
 }
 oUnmap(c,r,sub);
}
static void copyCB(ID3D11Resource* r,const D3D11_BOX* box,const void* src){
 if(!r||r!=(ID3D11Resource*)frameCB||!src)return;
 if(!cbSize){D3D11_BUFFER_DESC d;frameCB->GetDesc(&d);cbSize=d.ByteWidth<=sizeof(cbData)?d.ByteWidth:0;}
 UINT off=box?box->left:0,len=box?box->right-box->left:cbSize;
 if(cbSize&&off+len<=cbSize){memcpy(cbData+off,src,len);if(!box)cbValid=true;cbDirty=true;}
}
static void STDMETHODCALLTYPE hkUpdate(ID3D11DeviceContext* c,ID3D11Resource* r,UINT sub,const D3D11_BOX* box,const void* src,UINT rp,UINT dp){
 skyUpload(r,sub,box,src,rp);copyCB(r,box,src);oUpdate(c,r,sub,box,src,rp,dp);
}
static void STDMETHODCALLTYPE hkUpdate1(ID3D11DeviceContext* c,ID3D11Resource* r,UINT sub,const D3D11_BOX* box,const void* src,UINT rp,UINT dp,UINT fl){
 skyUpload(r,sub,box,src,rp);copyCB(r,box,src);oUpdate1(c,r,sub,box,src,rp,dp,fl);
}
// Clears of a target that has eye copies clear the copies too.
static void STDMETHODCALLTYPE hkClearRTV(ID3D11DeviceContext* c,ID3D11RenderTargetView* v,const FLOAT col[4]){
 oClearRTV(c,v,col);
 if(c!=ctx||!v)return;
 if(stage==stOff){memcpy(clearColor,col,sizeof(clearColor));return;}
 ID3D11Resource* r=nullptr;v->GetResource(&r);
 {char a[80];trace("clear %s eyes %d",desc(r,a),findMirror(r,0)!=nullptr);}
 for(int e=0;e<2;e++)if(Mirror* m=findMirror(r,e))if(auto mv=mirrorRTV(m,v)){oClearRTV(c,mv,col);m->written=frameNo;}
 if(r)r->Release();
}
static void STDMETHODCALLTYPE hkClearDSV(ID3D11DeviceContext* c,ID3D11DepthStencilView* v,UINT fl,FLOAT z,UINT8 st){
 oClearDSV(c,v,fl,z,st);
 if(stage==stOff||c!=ctx||!v)return;
 ID3D11Resource* r=nullptr;v->GetResource(&r);
 for(int e=0;e<2;e++)if(Mirror* m=findMirror(r,e))if(auto mv=mirrorDSV(m,v))oClearDSV(c,mv,fl,z,st);
 if(r)r->Release();
}
// A copy or resolve of a texture the eyes drew into this frame (MSAA resolve, the renderer's screen copy) is repeated
// between the eye copies.
static Mirror* copiedEye(ID3D11DeviceContext* c,ID3D11Resource* src,int e){
 return stage==stOff||c!=ctx||own?nullptr:drawnMirror(src,e);
}
static void STDMETHODCALLTYPE hkCopyRegion(ID3D11DeviceContext* c,ID3D11Resource* dst,UINT ds,UINT x,UINT y,UINT z,ID3D11Resource* src,UINT ss,const D3D11_BOX* box){
 oCopyRegion(c,dst,ds,x,y,z,src,ss,box);
 if(stage!=stOff&&c==ctx&&!own){char a[80],b[80];trace("copy region %s <- %s eye %d box %d at %u %u",desc(dst,a),desc(src,b),copiedEye(c,src,0)!=nullptr,int(box!=nullptr),x,y);}
 // shortcut: only a whole copy is repeated; the renderer makes no other of its screen. Scale the box by the eye's part if one shows up.
 if(!box&&!x&&!y)for(int e=0;e<2;e++)if(Mirror* m=copiedEye(c,src,e))if(Mirror* d=makeMirror(dst,e)){oCopyRegion(c,d->tex,ds,0,0,z,m->tex,ss,nullptr);d->written=frameNo;}
}
static void STDMETHODCALLTYPE hkCopy(ID3D11DeviceContext* c,ID3D11Resource* dst,ID3D11Resource* src){
 oCopy(c,dst,src);
 if(stage!=stOff&&c==ctx&&!own){char a[80],b[80];trace("copy %s <- %s eye %d",desc(dst,a),desc(src,b),copiedEye(c,src,0)!=nullptr);}
 for(int e=0;e<2;e++)if(Mirror* m=copiedEye(c,src,e))if(Mirror* d=makeMirror(dst,e)){oCopy(c,d->tex,m->tex);d->written=frameNo;}
}
static void STDMETHODCALLTYPE hkResolve(ID3D11DeviceContext* c,ID3D11Resource* dst,UINT ds,ID3D11Resource* src,UINT ss,DXGI_FORMAT f){
 oResolve(c,dst,ds,src,ss,f);
 if(stage!=stOff&&c==ctx&&!own){char a[80],b[80];trace("resolve %s <- %s eye %d",desc(dst,a),desc(src,b),copiedEye(c,src,0)!=nullptr);}
 for(int e=0;e<2;e++)if(Mirror* m=copiedEye(c,src,e))if(Mirror* d=makeMirror(dst,e)){oResolve(c,d->tex,ds,m->tex,ss,f);d->written=frameNo;}
}
// Points the context at our table (see Swap). Again whenever the context's table pointer is not ours (a new context, or
// the runtime set it back); the table is rebuilt from the runtime's current entries each time.
static bool hookContext(ID3D11DeviceContext* c){
 void** v=*(void***)c;
 Swap* s=nullptr;for(auto& x:swaps)if(x.c==c){s=&x;break;}
 if(s&&v==s->table)return true;
 if(s)repatches++;else for(auto& x:swaps)if(!x.c){s=&x;break;}
 if(!s)s=&swaps[0];  // shortcut: a fifth device reuses the first entry; the game makes one device per window
 struct{int slot;void* fn;}h[]={{vtDrawIndexed,(void*)hkDrawIndexed},{vtDraw,(void*)hkDraw},{vtMap,(void*)hkMap},{vtUnmap,(void*)hkUnmap},
  {vtDrawIndexedInstanced,(void*)hkDrawIndexedInst},{vtDrawInstanced,(void*)hkDrawInst},{vtUpdateSubresource,(void*)hkUpdate},
  {vtClearRTV,(void*)hkClearRTV},{vtClearDSV,(void*)hkClearDSV},{vtCopySubresourceRegion,(void*)hkCopyRegion},
  {vtCopyResource,(void*)hkCopy},{vtResolve,(void*)hkResolve},{vtUpdateSubresource1,(void*)hkUpdate1}};
 // The runtime's table first, then the context switched over in one pointer write.
 if(!s->thunks){
  // Thunk i: mov rax,[&s->rt]; jmp [rax+8*i]. rax is free at a call; the arguments stay untouched.
  auto p=(unsigned char*)VirtualAlloc(nullptr,152*16,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);if(!p)return false;
  for(int i=0;i<152;i++){unsigned char* t=p+16*i;void* at=&s->rt;int d=8*i;
   t[0]=0x48;t[1]=0xA1;memcpy(t+2,&at,8);t[10]=0xFF;t[11]=0xA0;memcpy(t+12,&d,4);}
  DWORD old;VirtualProtect(p,152*16,PAGE_EXECUTE_READ,&old);FlushInstructionCache(GetCurrentProcess(),p,152*16);s->thunks=p;
 }
 s->rt=v;s->c=c;
 for(int i=0;i<152;i++)s->table[i]=s->thunks+16*i;
 for(auto& x:h)s->table[x.slot]=x.fn;
 InterlockedExchangePointer((void**)c,s->table);
 return true;
}

// The right eye needs the game's own context hooked; 8 in hooks says it is.
static bool ensureContext(){
 if(ctx&&hookContext(ctx)){contextHooked=true;InterlockedOr(&hdr->hooks,8);return true;}
 return false;
}
// After the world the canvas is narrowed to the HUD region in the middle of the view (as in 0.06), so the game lays out
// its HUD there with its fonts at their own size. UCanvas fields (this Engine.dll, from UCanvas::Update): OrgX/OrgY 0x80,
// ClipX/ClipY 0x88, SizeX/SizeY 0xB0; UViewport::Canvas 0xB0.
// shortcut: offsets of this HP2 Extended build only (the functions are found by name, these are not); recheck on an engine update.
static const int vpCanvas=0xB0,cvOrg=0x80,cvClip=0x88,cvSize=0xB0;
static void* drawViewport;static bool canvasSet;static float savedOrg[2],savedClip[2];static int savedSize[2];
// The HUD calls Canvas.Reset, which sets OrgX/OrgY back to the Canvas class's defaults: VRConsole moves those defaults
// (from FrameX/FrameY against the narrowed SizeX/SizeY), so the HUD lands in the middle and not in the top-left corner.
static void insetCanvas(){
 if(!drawViewport||canvasSet)return;
 char* c=*(char**)((char*)drawViewport+vpCanvas);if(!c)return;
 int* size=(int*)(c+cvSize);float* org=(float*)(c+cvOrg);float* clip=(float*)(c+cvClip);
 if(size[0]<64||size[1]<64)return;
 savedSize[0]=size[0];savedSize[1]=size[1];savedOrg[0]=org[0];savedOrg[1]=org[1];savedClip[0]=clip[0];savedClip[1]=clip[1];canvasSet=true;
 int nx,ny;hudRegion(size[0],size[1],view.fov,nx,ny);
 org[0]=float((size[0]-nx)/2);org[1]=float((size[1]-ny)/2);clip[0]=float(nx);clip[1]=float(ny);size[0]=nx;size[1]=ny;
}
static void restoreCanvas(){
 if(!canvasSet)return;canvasSet=false;
 char* c=*(char**)((char*)drawViewport+vpCanvas);if(!c)return;
 int* size=(int*)(c+cvSize);float* org=(float*)(c+cvOrg);float* clip=(float*)(c+cvClip);
 size[0]=savedSize[0];size[1]=savedSize[1];org[0]=savedOrg[0];org[1]=savedOrg[1];clip[0]=savedClip[0];clip[1]=savedClip[1];
}
// ---- Sky and coronas: depth the engine's own drawing gets wrong for two eyes ----
// Offsets of this HP2 Extended build's Render.dll, read from URender::DrawFrame; sceneHooks is set only for that exact file.
// The sky zone is a small box around its own camera, so each sky frame is drawn with no eye distance: infinitely far.
// DrawFrame draws every light's corona 25 UU ahead of the camera, scaled to look right for one eye. Two eyes saw it
// 40 cm away, whatever the candle's distance.
// DrawActorSprite (candle flames) places and sizes a sprite by its real depth but draws it 32 UU nearer, so the candle does
// not hide it. The renderer takes that depth's absolute value, so near a candle the eyes saw the flame at |depth-32|.
typedef void(*SceneNodeFn)(void*,void*);
struct Plane{float v[4];};
typedef void(*DrawIconFn)(void*,void*,float,float,float,float,void*,float,Plane*,Plane*,unsigned long long);
static const DWORD renderStamp=0x68b1b96b;static const int vtSceneNode=0x1A8/8,vpRenDev=0xC0;
static bool sceneHooks;static SceneNodeFn origSceneNode;static DrawIconFn origDrawIcon;
static char *skyClass,*coronaReturn,*spriteReturn;static void* sceneFrame;
static const float spriteForward=32;  // Actor.SpriteProjForward: the class default, which no class or map of the game overrides
// A sprite's real depth from the one it is drawn at. The drawn one is kept ahead of the camera and nearer than the real one.
static float spriteDepth(float& z){float depth=z+spriteForward;if(z<depth/2)z=depth/2;return depth;}
static bool skyFrame(char* frame){
 char* level=*(char**)(frame+8);char* model=level?*(char**)(level+0x150):nullptr;if(!model)return false;
 char* zone=*(char**)(model+0x200+80*size_t(*(int*)(frame+0x2C)));if(!zone)return false;
 for(char* c=*(char**)(zone+0x48);c;c=*(char**)(c+0x70))if(c==skyClass)return true;
 return false;
}
// The renderer draws what it has batched, then takes the new frame: the old batch keeps the old scale.
static void hookSceneNode(void* dev,void* frame){
 origSceneNode(dev,frame);
 if(stage!=stWorld||!frame)return;
 sceneFrame=frame;eyeScale=skyFrame((char*)frame)?0.f:1.f;
 static bool logged=false;
 if(!eyeScale&&!logged){logged=true;bool was=tracing;tracing=true;trace("Sky zone: drawn at infinity");tracing=was;}
}
static void hookDrawIcon(void* canvas,void* tex,float x,float y,float xl,float yl,void* span,float z,Plane* color,Plane* fog,unsigned long long flags){
 char* sp=(char*)_AddressOfReturnAddress()+8;
 bool corona=_ReturnAddress()==coronaReturn;
 // Past 15 m a sprite's error is under 0.2 pixels: it stays in the renderer's batch. Sky sprites (scale 0) are already right.
 bool sprite=_ReturnAddress()==spriteReturn&&eyeScale==1&&z<900;
 if(stage!=stWorld||!(corona||sprite)||!sceneFrame){origDrawIcon(canvas,tex,x,y,xl,yl,span,z,color,fog,flags);return;}
 // DrawFrame keeps the light's camera-space depth at rsp+1A8.
 float depth=corona?*(float*)(sp+0x1A8):spriteDepth(z);void* dev=*(void**)(*(char**)sceneFrame+vpRenDev);
 // Each one is a batch of its own, drawn before DrawWorld ends (the last one used to come out with the HUD).
 origSceneNode(dev,sceneFrame);
 eyeScale=depth>1?z/depth:1;
 origDrawIcon(canvas,tex,x,y,xl,yl,span,z,color,fog,flags);
 origSceneNode(dev,sceneFrame);
 eyeScale=1;
 static bool logged[2];
 if(!logged[corona]){logged[corona]=true;bool was=tracing;tracing=true;trace("%s: drawn at %g, light at %g UU",corona?"Corona":"Sprite",z,depth);tracing=was;}
}
// The renderer's class exports no functions: its SetSceneNode is taken from the live object.
static void hookRenderer(void* frame){
 void* dev=*(void**)(*(char**)frame+vpRenDev);if(!sceneHooks||!dev)return;
 void** slot=*(void***)dev+vtSceneNode;
 if(*slot!=(void*)hookSceneNode)patch(slot,(void*)hookSceneNode,(void**)&origSceneNode);
}
static void hookDrawWorld(void* self,void* frame){
 if(repeat){insetCanvas();return;}  // the HUD is laid out as in the frames that are shown
 static int depth;
 // Only the player's view (the first DrawWorld of a frame); portals drawn from the canvas later are left alone.
 bool outer=stereoFrame&&!depth&&!worldSeen&&ctx;
 static int worldFrames;
 if(outer){worldSeen=true;eyeDist=2*view.shift;if(traced<4&&(++worldFrames==300||missedRight==25))tracing=true;hookRenderer(frame);sceneFrame=nullptr;worldBegin();}
 depth++;origDrawWorld(self,frame);depth--;
 if(outer&&stage==stWorld){
  // The renderer still holds its last batch, often candle flames (sprites): drawn now, as world. Left waiting, it came
  // out with the HUD and its 1.5 m shift, so flames jumped off their candles as the view turned (user's video).
  if(sceneFrame){
   LONG before=drawsSeen;origSceneNode(*(void**)(*(char**)frame+vpRenDev),frame);
   static bool logged=false;
   if(!logged&&drawsSeen!=before){logged=true;bool was=tracing;tracing=true;trace("World end: last batch kept in the world (frame %u)",frameNo);tracing=was;}
  }
  worldEnd();insetCanvas();
 }
}
// One frame per head pose. Left alone the game drew each pose two or three times when the graphics card was the limit
// (70 frames a second for 29 poses), and HP2VR.exe's own work waited behind those frames.
static void waitPose(){
 static bool fine=timeBeginPeriod(1)==TIMERR_NOERROR;(void)fine;  // Sleep(1) is 1 to 2 ms with it, else up to 16
 for(int i=0;i<25&&hdr->sent==frameTag;i++)Sleep(1);  // a silent HP2VR.exe: on after 25 to 50 ms
}
static void hookDraw(void* self,void* viewport,int blit,unsigned char* hit,int* hitSize,int extra){
 static bool inside;
 pollView();if(!inside)ensureContext();
 bool on=!inside&&view.on&&GetTickCount64()-view.time<250&&!hit&&hdr&&hdr->window&&shared&&ctx&&contextHooked&&!hdr->pairFail;
 if(!on){origDraw(self,viewport,blit,hit,hitSize,extra);return;}
 // The game reads a pose in one tick and draws with it in the next. The frame between would be the last one again, at full
 // cost; it is run without its world, because the game skips a whole tick when its Draw is skipped (then no pose comes at all).
 static ULONGLONG drawnAt;repeat=frameTag==view.id&&GetTickCount64()-drawnAt<60;if(!repeat)drawnAt=GetTickCount64();
 inside=true;stereoFrame=true;frameSet=worldSeen=false;frameNo++;pickEyes(hdr->width,hdr->height);frameTag=view.id;drawViewport=viewport;
 origDraw(self,viewport,blit,hit,hitSize,extra);  // Present (inside, from the viewport's Unlock) shares both eyes
 restoreCanvas();stereoOff();inside=repeat=false;
 waitPose();
}
// Points every vtable slot (and stored pointer) holding target in the game's own modules at hook; returns the count.
static int redirect(void* target,void* hook){
 if(!target)return 0;
 wchar_t dir[MAX_PATH];DWORD n=GetModuleFileNameW(nullptr,dir,MAX_PATH);wchar_t* slash=wcsrchr(dir,L'\\');
 if(!n||!slash)return 0;size_t dn=slash+1-dir;
 HMODULE mods[1024];DWORD need=0;int count=0;
 if(!EnumProcessModules(GetCurrentProcess(),mods,sizeof(mods),&need))return 0;
 for(DWORD i=0;i<need/sizeof(HMODULE)&&i<1024;i++){
  wchar_t path[MAX_PATH];if(!GetModuleFileNameW(mods[i],path,MAX_PATH)||_wcsnicmp(path,dir,dn)||wcschr(path+dn,L'\\'))continue;
  auto base=(unsigned char*)mods[i];auto nt=(IMAGE_NT_HEADERS*)(base+((IMAGE_DOS_HEADER*)base)->e_lfanew);
  auto sec=IMAGE_FIRST_SECTION(nt);
  for(int s=0;s<nt->FileHeader.NumberOfSections;s++,sec++){
   DWORD ch=sec[0].Characteristics;
   if(!(ch&IMAGE_SCN_CNT_INITIALIZED_DATA)||(ch&IMAGE_SCN_MEM_EXECUTE)||!(ch&IMAGE_SCN_MEM_READ))continue;
   auto p=(void**)(base+sec->VirtualAddress);size_t words=sec->Misc.VirtualSize/sizeof(void*);
   for(size_t w=0;w<words;w++)if(p[w]==target){void* old;if(patch(&p[w],hook,&old))count++;}
  }
 }
 return count;
}
// Returns false only while Engine.dll or Render.dll is not loaded yet (HP2VR.exe injects before the game loads Render.dll).
static bool hookEngine(){
 HMODULE engine=GetModuleHandleW(L"Engine.dll"),render=GetModuleHandleW(L"Render.dll");
 if(!engine||!render)return false;
 origDraw=(DrawFn)GetProcAddress(engine,"?Draw@UGameEngine@@UEAAXPEAVUViewport@@HPEAEPEAHH@Z");
 origMasterFrame=(MasterFrameFn)GetProcAddress(render,"?CreateMasterFrame@URender@@UEAAPEAUFSceneNode@@PEAVUViewport@@VFVector@@VFRotator@@PEAUFScreenBounds@@H@Z");
 origDrawWorld=(DrawWorldFn)GetProcAddress(render,"?DrawWorld@URender@@UEAAXPEAUFSceneNode@@@Z");
 if(!origDraw||!origMasterFrame||!origDrawWorld)return true;
 // The view socket first: once Draw is hooked it is read every frame.
 WSADATA wsa;if(WSAStartup(MAKEWORD(2,2),&wsa))return true;
 viewSock=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
 sockaddr_in a={};a.sin_family=AF_INET;a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);a.sin_port=htons(27944);
 u_long nonblock=1;
 if(viewSock==INVALID_SOCKET||bind(viewSock,(sockaddr*)&a,sizeof(a))||ioctlsocket(viewSock,FIONBIO,&nonblock)){
  if(viewSock!=INVALID_SOCKET)closesocket(viewSock);viewSock=INVALID_SOCKET;return true;}
 LONG got=0;
 if(redirect((void*)origMasterFrame,(void*)hookMasterFrame))got|=2;
 if(redirect((void*)origDrawWorld,(void*)hookDrawWorld))got|=4;
 // Before Draw, which starts using them.
 auto nt=(IMAGE_NT_HEADERS*)((char*)render+((IMAGE_DOS_HEADER*)render)->e_lfanew);
 skyClass=(char*)GetProcAddress(engine,"?PrivateStaticClass@ASkyZoneInfo@@0VUClass@@A");
 origDrawIcon=(DrawIconFn)GetProcAddress(engine,"?DrawIcon@UCanvas@@UEAAXPEAVUMaterial@@MMMMPEAVFSpanBuffer@@MVFPlane@@2_K@Z");
 if(nt->FileHeader.TimeDateStamp==renderStamp&&skyClass&&origDrawIcon){
  coronaReturn=(char*)render+0x34F18;spriteReturn=(char*)render+0x43D57;sceneHooks=redirect((void*)origDrawIcon,(void*)hookDrawIcon)>0;
 }
 if(got==6&&redirect((void*)origDraw,(void*)hookDraw))got|=1;
 InterlockedOr(&hdr->hooks,got);
 return true;
}

// Crash note: the first access violation (or other fatal exception) in the game is written to HP2VR-crash.txt next to
// this DLL: where it happened and the code addresses found on the stack (module+offset), so a crash report needs no dump.
// shortcut: first-chance, so an exception the game would have handled is written too; only the first three are kept.
static LONG WINAPI crashNote(EXCEPTION_POINTERS* x){
 static volatile LONG notes;DWORD code=x->ExceptionRecord->ExceptionCode;
 if(code!=EXCEPTION_ACCESS_VIOLATION&&code!=EXCEPTION_ILLEGAL_INSTRUCTION&&code!=EXCEPTION_STACK_OVERFLOW&&code!=EXCEPTION_INT_DIVIDE_BY_ZERO&&code!=0xC0000374)
  return EXCEPTION_CONTINUE_SEARCH;
 if(InterlockedIncrement(&notes)>3)return EXCEPTION_CONTINUE_SEARCH;
 wchar_t path[MAX_PATH];HMODULE self;
 GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,(LPCWSTR)&crashNote,&self);
 DWORD n=GetModuleFileNameW(self,path,MAX_PATH);wchar_t* slash=wcsrchr(path,L'\\');if(!n||!slash)return EXCEPTION_CONTINUE_SEARCH;
 wcscpy_s(slash+1,MAX_PATH-(slash+1-path),L"HP2VR-crash.txt");
 HANDLE f=CreateFileW(path,FILE_APPEND_DATA,FILE_SHARE_READ,nullptr,OPEN_ALWAYS,0,nullptr);if(f==INVALID_HANDLE_VALUE)return EXCEPTION_CONTINUE_SEARCH;
 char line[400];DWORD w;
 auto where=[&](ULONG64 a,char* out,size_t sz)->bool{
  HMODULE m=nullptr;char name[MAX_PATH]="";
  if(!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,(LPCSTR)a,&m)||!m)return false;
  GetModuleFileNameA(m,name,MAX_PATH);const char* b=strrchr(name,'\\');
  snprintf(out,sz,"%s+0x%llx",b?b+1:name,a-(ULONG64)m);return true;
 };
 char at[300]="?";where((ULONG64)x->ExceptionRecord->ExceptionAddress,at,sizeof(at));
 SYSTEMTIME t;GetLocalTime(&t);
 int len=snprintf(line,sizeof(line),"%04d-%02d-%02d %02d:%02d:%02d exception 0x%08lX at %s (address 0x%llx) frame %u stage %d\r\n",
  t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond,code,at,
  x->ExceptionRecord->NumberParameters>1?(ULONG64)x->ExceptionRecord->ExceptionInformation[1]:0ull,frameNo,stage);
 WriteFile(f,line,len,&w,nullptr);
 // Return addresses: every stack word that points into a loaded module (some are stale, the first ones are the caller chain).
 ULONG64* sp=(ULONG64*)x->ContextRecord->Rsp;int found=0;
 for(int i=0;i<2048&&found<40;i++){
  ULONG64 v;__try{v=sp[i];}__except(EXCEPTION_EXECUTE_HANDLER){break;}
  char m[300];if(v>0x10000&&where(v,m,sizeof(m))){len=snprintf(line,sizeof(line),"  stack+%d %s\r\n",i*8,m);WriteFile(f,line,len,&w,nullptr);found++;}
 }
 CloseHandle(f);
 return EXCEPTION_CONTINUE_SEARCH;
}
// Swap chains of the same DXGI class share one vtable: a throwaway swap chain shows where Present lives.
static DWORD WINAPI install(void*){
 wchar_t mapName[64];sharedMapName(mapName,64,GetCurrentProcessId());
 mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(SharedFrame),mapName);
 if(!mapping)return 1;
 hdr=(SharedFrame*)MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(SharedFrame));
 if(!hdr)return 1;
 hdr->magic=sharedMagic;
 AddVectoredExceptionHandler(1,crashNote);
 HWND w=CreateWindowExW(0,L"STATIC",L"hp2vrhook",WS_POPUP,0,0,64,64,nullptr,nullptr,nullptr,nullptr);
 DXGI_SWAP_CHAIN_DESC sd={};sd.BufferCount=1;sd.BufferDesc.Width=sd.BufferDesc.Height=64;
 sd.BufferDesc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;sd.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
 sd.OutputWindow=w;sd.SampleDesc.Count=1;sd.Windowed=TRUE;sd.SwapEffect=DXGI_SWAP_EFFECT_DISCARD;
 IDXGISwapChain* sc=nullptr;ID3D11Device* d=nullptr;ID3D11DeviceContext* c=nullptr;
 if(SUCCEEDED(D3D11CreateDeviceAndSwapChain(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&sd,&sc,&d,nullptr,&c))){
  void** vt=*(void***)sc;
  bool ok=patch(&vt[8],(void*)hookPresent,(void**)&origPresent);
  IDXGISwapChain1* sc1=nullptr;
  if(SUCCEEDED(sc->QueryInterface(__uuidof(IDXGISwapChain1),(void**)&sc1))){
   void** vt1=*(void***)sc1;
   ok=patch(&vt1[22],(void*)hookPresent1,(void**)&origPresent1)&&ok;
   sc1->Release();
  }
  sc->Release();c->Release();d->Release();
  if(ok)InterlockedExchange(&ready,1);
 }
 DestroyWindow(w);
 // The engine hooks wait for Render.dll (up to 2 min); frames are shared meanwhile.
 if(ready)for(int i=0;i<1200&&!hookEngine();i++)Sleep(100);
 return 0;
}
// 1 once Present is hooked (used by the tests).
extern "C" __declspec(dllexport) LONG hp2vrHookReady(){return ready;}
// For the tests: the view parser and the HUD region.
extern "C" __declspec(dllexport) int hp2vrParseView(const char* s,float* out){
 bool ok=parseView(s);out[0]=view.on?view.shift:0;out[1]=float(view.facing.Yaw);return ok;
}
// For the tests, what hookDraw and hookDrawWorld do around the game's draws: 1 a stereo frame starts and its world
// begins (half eye distance shift, frame id), 2 the world ends, 0 the frame ends without a present.
extern "C" __declspec(dllexport) void hp2vrStereo(int phase,float shift,int id){
 if(phase==1){ensureContext();view.shift=shift;view.fov=90;stereoFrame=true;frameNo++;pickEyes(hdr->width,hdr->height);frameTag=id;eyeDist=2*shift;worldBegin();}
 else if(phase==2&&stage==stWorld)worldEnd();
 else if(phase==0)stereoOff();
}
// For the tests: a stereo frame that draws no world (hookDraw without DrawWorld).
extern "C" __declspec(dllexport) void hp2vrStereoNoWorld(int id){stereoFrame=true;frameNo++;frameTag=id;}
// For the tests: what the sky (0) and corona hooks set around their draws.
extern "C" __declspec(dllexport) void hp2vrEyeScale(float s){eyeScale=s;}
extern "C" __declspec(dllexport) float hp2vrSpriteDepth(float* z){return spriteDepth(*z);}
extern "C" __declspec(dllexport) LONG hp2vrContextCalls(){return contextHooked?contextCalls:-1;}
extern "C" __declspec(dllexport) void hp2vrShiftProj(float* m,float d){shiftProj(m,d);}
extern "C" __declspec(dllexport) void hp2vrHudRegion(int sx,int sy,float fov,int* nx,int* ny){hudRegion(sx,sy,fov,*nx,*ny);}

BOOL WINAPI DllMain(HINSTANCE h,DWORD reason,void*){
 if(reason==DLL_PROCESS_ATTACH){
  DisableThreadLibraryCalls(h);
  // Pin the DLL: the hooks stay in the vtable after HP2VR.exe exits.
  HMODULE self;GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,(LPCWSTR)&install,&self);
  if(HANDLE t=CreateThread(nullptr,0,install,nullptr,0,nullptr))CloseHandle(t);
 }
 return TRUE;
}
