#pragma once
// Frame sharing between the game and HP2VR.exe, instead of capturing the window from the desktop.
// hp2vrhook.dll (loaded into Game.exe by HP2VR.exe) copies each presented back buffer into a shared GPU texture
// with a keyed mutex; HP2VR.exe opens it by name. Both sides use key 0 and never wait long for each other.
// With full frames the hook also draws every draw of the world a second time for the right eye and shares both side by side.
#include <windows.h>
#include <d3d11_1.h>
#include <stdio.h>
// What each eye's picture is: w x h pixels that hold the part {left,top,right,bottom} (0..1) of the game's wide picture.
struct EyePictures{unsigned w,h;float box[2][4];};
struct SharedFrame{
 unsigned magic,width,height,format;
 volatile LONG generation;  // bumped when the texture is recreated (window resize); the name carries it
 volatile LONG count;       // bumped after every copied frame
 unsigned long long window; // set by HP2VR.exe: only swap chains of this top-level window are shared
 unsigned failWidth,failHeight,failFormat;long failHr;  // the last back buffer that could not be shared, and why
 // Full frames (VRLink sends the view, hook.cpp draws the game once per eye): the texture holds two eye pictures side by side.
 // eyes: 2 when the last shared frame holds the left eye at x 0 and the right eye at x made.w, else 1 (a back buffer at x 0).
 volatile LONG eyes;
 volatile LONG hooks;     // hooked: 1 UGameEngine::Draw, 2 URender::CreateMasterFrame, 4 URender::DrawWorld, 8 the game's D3D11 context
 volatile LONG pairFail;  // set when the right eye stopped reaching the back buffer: full frames are then off for this game
 volatile LONG tag;       // full frames: VRLink's frame id the pair was drawn for (-1 for a single frame)
 EyePictures ask;         // the eye pictures HP2VR.exe wants (none: the whole picture at the back buffer's size)
 EyePictures made;        // the ones the last shared pair holds
 volatile LONG sent;      // the frame id of the newest head pose HP2VR.exe sent to the game
};
const unsigned sharedMagic=0x48503256;  // "HP2V"
// Names carry the game's process id, so a second game (or a test) never meets another one's frames.
inline void sharedMapName(wchar_t* out,size_t n,DWORD pid){swprintf(out,n,L"Local\\HP2VR.Frame.%lu",pid);}
inline void sharedTexName(wchar_t* out,size_t n,DWORD pid,LONG generation){swprintf(out,n,L"Local\\HP2VR.FrameTex.%lu.%ld",pid,generation);}

// HP2VR.exe side: the newest shared frame as a texture on our device (same GPU as the game), or null.
struct SharedReader{
 HANDLE map=nullptr;SharedFrame* hdr=nullptr;LONG gen=-1,count=-1;
 ID3D11Texture2D* tex=nullptr;IDXGIKeyedMutex* km=nullptr;ID3D11Texture2D* copy=nullptr;
 ULONGLONG lastNew=0,retryAt=0;LONG retryGen=-1;
 int eyes=1,tag=-1;  // of the frame next() returned: 2 = both eyes side by side, as made says; tag: its frame id
 EyePictures made={};
 // The game can draw full frames: every hook is in and the right eye keeps reaching the back buffer.
 bool fullFrames()const{return live()&&hdr->hooks==15&&!hdr->pairFail;}
 void drop(){if(km)km->Release();if(tex)tex->Release();if(copy)copy->Release();km=nullptr;tex=nullptr;copy=nullptr;gen=-1;}
 // A new game process: open its mapping afresh and try again even if the last one failed.
 void reset(){drop();if(hdr)UnmapViewOfFile(hdr);if(map)CloseHandle(map);hdr=nullptr;map=nullptr;count=-1;retryGen=-1;retryAt=lastNew=0;}
 ~SharedReader(){reset();}
 // Frames arrived within the last second: the game side is alive.
 bool live()const{return hdr&&copy&&lastNew&&GetTickCount64()-lastNew<1000;}
 // The renderer replaces the startup texture during window changes. A missed
 // open must not lock the whole session into portals, which omit the native HUD.
 ID3D11Texture2D* retry(LONG generation,HRESULT hr){
  if(retryGen!=generation)printf("Shared frames: texture %ld unavailable (0x%08lX), retrying\n",generation,hr);
  drop();retryGen=generation;retryAt=GetTickCount64()+200;return nullptr;
 }
 long saidHr=0;DWORD gamePid=0;
 ID3D11Texture2D* next(ID3D11Device* dev,ID3D11DeviceContext* ctx,HWND window){
  if(!hdr){
   DWORD pid=0;GetWindowThreadProcessId(window,&pid);
   wchar_t name[64];sharedMapName(name,64,pid);gamePid=pid;
   map=OpenFileMappingW(FILE_MAP_READ|FILE_MAP_WRITE,FALSE,name);
   if(!map)return nullptr;
   hdr=(SharedFrame*)MapViewOfFile(map,FILE_MAP_READ|FILE_MAP_WRITE,0,0,sizeof(SharedFrame));
   if(!hdr){CloseHandle(map);map=nullptr;return nullptr;}
  }
  if(hdr->magic!=sharedMagic)return nullptr;
  hdr->window=(unsigned long long)window;
  if(hdr->failHr!=saidHr){saidHr=hdr->failHr;
   printf("Shared frames: the game's %ux%u frame (format %u) cannot be shared (0x%08lX), using window capture\n",
    hdr->failWidth,hdr->failHeight,hdr->failFormat,saidHr);}
  LONG c=hdr->count;
  const LONG generation=hdr->generation;
  if(generation==0||(c==count&&gen==generation))return nullptr;
  if(gen!=generation){
   if(retryGen==generation&&GetTickCount64()<retryAt)return nullptr;
   drop();
   // HP2 Extended's renderer draws into a linear FP16 back buffer; BGRA is what a plain swap chain (and the test) uses.
   if(hdr->format!=DXGI_FORMAT_B8G8R8A8_UNORM&&hdr->format!=DXGI_FORMAT_R16G16B16A16_FLOAT)return retry(generation,DXGI_ERROR_UNSUPPORTED);
   ID3D11Device1* d1=nullptr;
   if(FAILED(dev->QueryInterface(__uuidof(ID3D11Device1),(void**)&d1)))return retry(generation,E_NOINTERFACE);
   wchar_t name[64];sharedTexName(name,64,gamePid,generation);
   HRESULT hr=d1->OpenSharedResourceByName(name,DXGI_SHARED_RESOURCE_READ|DXGI_SHARED_RESOURCE_WRITE,__uuidof(ID3D11Texture2D),(void**)&tex);
   d1->Release();
   if(FAILED(hr))return retry(generation,hr);
   hr=tex->QueryInterface(__uuidof(IDXGIKeyedMutex),(void**)&km);
   if(FAILED(hr))return retry(generation,hr);
   D3D11_TEXTURE2D_DESC d;tex->GetDesc(&d);
   d.MiscFlags=0;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
   hr=dev->CreateTexture2D(&d,nullptr,&copy);
   if(FAILED(hr))return retry(generation,hr);
   if(hdr->generation!=generation){drop();return nullptr;}
   gen=generation;retryGen=-1;
   printf("Shared frames: %ux%u from the game's renderer\n",d.Width,d.Height);
  }
  if(km->AcquireSync(0,5)!=S_OK)return nullptr;
  if(hdr->generation!=generation){km->ReleaseSync(0);drop();return nullptr;}
  ctx->CopyResource(copy,tex);eyes=hdr->eyes==2?2:1;tag=eyes==2?hdr->tag:-1;made=hdr->made;
  km->ReleaseSync(0);
  count=c;lastNew=GetTickCount64();
  return copy;
 }
};

// Loads hp2vrhook.dll (next to HP2VR.exe) into the game. Returns a line for HP2VR.log.
inline const char* loadHook(DWORD pid){
 wchar_t path[MAX_PATH];DWORD n=GetModuleFileNameW(nullptr,path,MAX_PATH);
 wchar_t* slash=wcsrchr(path,L'\\');if(!n||!slash)return "Shared frames: no module path";
 wcscpy_s(slash+1,MAX_PATH-(slash+1-path),L"hp2vrhook.dll");
 if(GetFileAttributesW(path)==INVALID_FILE_ATTRIBUTES)return "Shared frames: hp2vrhook.dll missing, using window capture";
 HANDLE h=OpenProcess(PROCESS_CREATE_THREAD|PROCESS_QUERY_INFORMATION|PROCESS_VM_OPERATION|PROCESS_VM_WRITE|PROCESS_VM_READ,FALSE,pid);
 if(!h)return "Shared frames: cannot open the game process";
 const char* r="Shared frames: cannot load hp2vrhook.dll into the game";
 size_t bytes=(wcslen(path)+1)*sizeof(wchar_t);
 void* mem=VirtualAllocEx(h,nullptr,bytes,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
 if(mem&&WriteProcessMemory(h,mem,path,bytes,nullptr)){
  auto load=(LPTHREAD_START_ROUTINE)GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"LoadLibraryW");
  HANDLE t=CreateRemoteThread(h,nullptr,0,load,mem,0,nullptr);
  if(t){
   DWORD code=0;
   if(WaitForSingleObject(t,5000)==WAIT_OBJECT_0&&GetExitCodeThread(t,&code)&&code)r="Shared frames: hp2vrhook.dll loaded";
   CloseHandle(t);
  }
 }
 if(mem)VirtualFreeEx(h,mem,0,MEM_RELEASE);
 CloseHandle(h);return r;
}
