#pragma once
#include <windows.h>
#include <psapi.h>
#include <stdio.h>
#include <string.h>
// The engine sets GUglyHackFlags bit 1 (PostRender) around the console's PostRender, and the renderers then draw meshes
// with Z compressed to 1/8 so HUD meshes stay in front. The eye portals are drawn in PostRender, so chests and trees
// showed over nearer walls. This patch makes UCanvas::execDrawPortal clear the bit while it calls Render->DrawWorld.
// shortcut: offsets of this HP2 Extended Engine.dll only; any other build is detected by its bytes and left unpatched.
namespace portalfix{
const DWORD callRva=0x8EBF5;   // call qword ptr [rax+120h]  (Render->DrawWorld in execDrawPortal)
const DWORD slotRva=0x8EC68;   // int3 padding after execDrawPortal, holds the stub's address
const DWORD flagsIat=0x1946C8; // Engine.dll's import of Core's GUglyHackFlags
const unsigned char callBytes[6]={0xFF,0x90,0x20,0x01,0x00,0x00};

// Stub: save the bit, clear it, call DrawWorld (rcx Render, rdx Frame as at the call site), restore the bit.
inline int stub(unsigned char* s,unsigned long long flags){
 unsigned char head[]={0x48,0x83,0xEC,0x28, 0x49,0xBA,0,0,0,0,0,0,0,0, 0x45,0x8B,0x1A, 0x44,0x89,0x5C,0x24,0x20,
  0x41,0x83,0x22,0xFE, 0x48,0x8B,0x01, 0xFF,0x90,0x20,0x01,0x00,0x00,
  0x49,0xBA,0,0,0,0,0,0,0,0, 0x44,0x8B,0x5C,0x24,0x20, 0x41,0x83,0xE3,0x01, 0x45,0x09,0x1A, 0x48,0x83,0xC4,0x28, 0xC3};
 memcpy(head+6,&flags,8);memcpy(head+37,&flags,8);
 memcpy(s,head,sizeof(head));return int(sizeof(head));
}
// The 6-byte call becomes call qword ptr [rip+disp] to the slot.
inline void redirect(unsigned char out[6],DWORD at,DWORD slot){
 int disp=int(slot-(at+6));out[0]=0xFF;out[1]=0x15;memcpy(out+2,&disp,4);
}

inline bool write(HANDLE h,unsigned long long at,const void* p,size_t n){
 DWORD old;if(!VirtualProtectEx(h,(void*)at,n,PAGE_EXECUTE_READWRITE,&old))return false;
 bool ok=WriteProcessMemory(h,(void*)at,p,n,nullptr);
 VirtualProtectEx(h,(void*)at,n,old,&old);FlushInstructionCache(h,(void*)at,n);return ok;
}

// Returns a line for HP2VR.log.
inline const char* apply(DWORD pid){
 HANDLE h=OpenProcess(PROCESS_QUERY_INFORMATION|PROCESS_VM_READ|PROCESS_VM_WRITE|PROCESS_VM_OPERATION,FALSE,pid);
 if(!h)return "Portal depth fix: cannot open the game process";
 const char* r="Portal depth fix: Engine.dll not found";
 HMODULE mods[512];DWORD need=0;
 if(EnumProcessModulesEx(h,mods,sizeof(mods),&need,LIST_MODULES_64BIT))
  for(DWORD i=0;i<need/sizeof(HMODULE)&&i<512;i++){
   wchar_t name[64];if(!GetModuleBaseNameW(h,mods[i],name,64)||_wcsicmp(name,L"Engine.dll"))continue;
   unsigned long long base=(unsigned long long)mods[i],flags=0,slot=0;unsigned char call[6],patched[6];
   redirect(patched,callRva,slotRva);
   ReadProcessMemory(h,(void*)(base+flagsIat),&flags,8,nullptr);
   ReadProcessMemory(h,(void*)(base+slotRva),&slot,8,nullptr);
   if(!ReadProcessMemory(h,(void*)(base+callRva),call,6,nullptr)){r="Portal depth fix: cannot read Engine.dll";break;}
   if(!memcmp(call,patched,6)){r="Portal depth fix: already active";break;}
   if(memcmp(call,callBytes,6)||slot!=0xCCCCCCCCCCCCCCCCull||!flags){r="Portal depth fix: unknown Engine.dll build, not patched";break;}
   unsigned char code[96];int n=stub(code,flags);
   void* mem=VirtualAllocEx(h,nullptr,4096,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE);
   if(!mem||!WriteProcessMemory(h,mem,code,n,nullptr)){r="Portal depth fix: cannot write the stub";break;}
   unsigned long long target=(unsigned long long)mem;
   r=write(h,base+slotRva,&target,8)&&write(h,base+callRva,patched,6)?"Portal depth fix: active":"Portal depth fix: cannot patch Engine.dll";
   break;
  }
 CloseHandle(h);return r;
}
}
