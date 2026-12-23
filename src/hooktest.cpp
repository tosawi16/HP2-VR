// End-to-end check of hp2vrhook.dll without the game: a swap chain presents a known color, the DLL shares it,
// and SharedReader on a second device reads the same color back.
// Build: cl /O2 /MT hooktest.cpp d3d11.lib dxgi.lib user32.lib d3dcompiler.lib  (hp2vrhook.dll next to it)
#include "sharedframe.h"
#include "controls.h"
#include "turn.h"
#include <d3dcompiler.h>
#include <assert.h>
#include <math.h>
#include <stdlib.h>
static void* topoReal;static int topoCalls;
static void STDMETHODCALLTYPE topoSpy(ID3D11DeviceContext* c,D3D11_PRIMITIVE_TOPOLOGY t){topoCalls++;((void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*,D3D11_PRIMITIVE_TOPOLOGY))topoReal)(c,t);}
// The middle of the pixels of one colour (white: the world, red: the HUD) in a part of a texture, 0..1 of that part.
static bool middle(ID3D11Device* dev,ID3D11DeviceContext* ctx,ID3D11Texture2D* t,UINT x0,UINT w,UINT h,bool white,double at[2]){
 D3D11_TEXTURE2D_DESC d;t->GetDesc(&d);d.Usage=D3D11_USAGE_STAGING;d.BindFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;d.MiscFlags=0;
 ID3D11Texture2D* st;if(FAILED(dev->CreateTexture2D(&d,nullptr,&st)))return false;
 ctx->CopyResource(st,t);D3D11_MAPPED_SUBRESOURCE m;if(FAILED(ctx->Map(st,0,D3D11_MAP_READ,0,&m)))return false;
 double sx=0,sy=0,n=0;
 for(UINT y=0;y<h;y++)for(UINT x=0;x<w;x++){
  unsigned p=((unsigned*)((char*)m.pData+y*m.RowPitch))[x0+x];int r=(p>>16)&255,g=(p>>8)&255;
  if(r>128&&(g>128)==white){sx+=x+.5;sy+=y+.5;n++;}
 }
 ctx->Unmap(st,0);st->Release();at[0]=sx/n/w;at[1]=sy/n/h;return n>0;
}
int main(){
 setvbuf(stdout,nullptr,_IONBF,0);  // an assert aborts: what was printed stays
 HWND w=CreateWindowExW(0,L"STATIC",L"hooktest",WS_POPUP,0,0,320,200,nullptr,nullptr,nullptr,nullptr);
 DXGI_SWAP_CHAIN_DESC sd={};sd.BufferCount=1;sd.BufferDesc.Width=320;sd.BufferDesc.Height=200;
 sd.BufferDesc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;sd.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
 sd.OutputWindow=w;sd.SampleDesc.Count=1;sd.Windowed=TRUE;sd.SwapEffect=DXGI_SWAP_EFFECT_DISCARD;
 IDXGISwapChain* sc;ID3D11Device* gameDev;ID3D11DeviceContext* gameCtx;
 assert(SUCCEEDED(D3D11CreateDeviceAndSwapChain(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&sd,&sc,&gameDev,nullptr,&gameCtx)));
 HMODULE hook=LoadLibraryW(L"hp2vrhook.dll");assert(hook);
 auto ready=(LONG(*)())GetProcAddress(hook,"hp2vrHookReady");assert(ready);
 for(int i=0;i<200&&!ready();i++)Sleep(10);
 assert(ready());
 // The "companion": its own device, like HP2VR.exe.
 ID3D11Device* dev;ID3D11DeviceContext* ctx;
 assert(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&dev,nullptr,&ctx)));
 SharedReader r;
 ID3D11Texture2D* bb;sc->GetBuffer(0,__uuidof(ID3D11Texture2D),(void**)&bb);
 ID3D11RenderTargetView* rtv;gameDev->CreateRenderTargetView(bb,nullptr,&rtv);
 ID3D11Texture2D* got=nullptr;
 // Nothing is shared before HP2VR.exe names the game window; the first call names it.
 sc->Present(0,0);Sleep(20);assert(!r.next(dev,ctx,w));
 // The startup window may retire its texture before the companion opens it.
 // Simulate a stale generation, then an unavailable name on the current one.
 sc->Present(0,0);
 assert(r.hdr&&r.hdr->generation);LONG liveGen=r.hdr->generation;r.hdr->generation=12345;
 assert(!r.next(dev,ctx,w));r.hdr->generation=liveGen;
 DWORD livePid=r.gamePid;r.gamePid=0;
 assert(!r.next(dev,ctx,w));r.gamePid=livePid;
 for(int i=0;i<100&&!got;i++){got=r.next(dev,ctx,w);if(!got)Sleep(10);}
 if(!got||!r.live()){puts("Shared texture recovery failed");return 11;}
 puts("Shared texture recovery OK");
 for(int frame=0;frame<3;frame++){
  float color[4]={.2f,.4f,frame/2.f,1};gameCtx->ClearRenderTargetView(rtv,color);
  sc->Present(0,0);
  got=nullptr;for(int i=0;i<50&&!got;i++){got=r.next(dev,ctx,w);if(!got)Sleep(2);}
  if(!got&&r.hdr)printf("no frame: window %llx (ours %p) gen %ld count %ld fail 0x%08lX\n",r.hdr->window,(void*)w,r.hdr->generation,r.hdr->count,r.hdr->failHr);
  assert(got&&r.live());
  // Two back buffers wide (room for full frames); a single frame is the left half.
  D3D11_TEXTURE2D_DESC d;got->GetDesc(&d);assert(d.Width==640&&d.Height==200&&r.eyes==1&&r.hdr->width==320);
  d.Usage=D3D11_USAGE_STAGING;d.BindFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
  ID3D11Texture2D* st;assert(SUCCEEDED(dev->CreateTexture2D(&d,nullptr,&st)));
  ctx->CopyResource(st,got);D3D11_MAPPED_SUBRESOURCE m;assert(SUCCEEDED(ctx->Map(st,0,D3D11_MAP_READ,0,&m)));
  unsigned px=((unsigned*)m.pData)[100*m.RowPitch/4+160];ctx->Unmap(st,0);st->Release();
  int b=px&255,g=(px>>8)&255,rr=(px>>16)&255;
  printf("frame %d: B %d G %d R %d\n",frame,b,g,rr);
  assert(abs(rr-51)<=1&&abs(g-102)<=1&&abs(b-int(frame*127.5f+.5f))<=1);
 }
 // No new Present: no new frame.
 assert(!r.next(dev,ctx,w));
 // Full frames, the way HP2 Extended's renderer draws: camera-space points times Proj (cbuffer b0, column-major) into
 // its own target, the HUD after the world, then a last pass that reads the target into the back buffer.
 {
  auto stereo=(void(*)(int,float,int))GetProcAddress(hook,"hp2vrStereo");assert(stereo);
  auto calls=(LONG(*)())GetProcAddress(hook,"hp2vrContextCalls");assert(calls);
  const char* src=
   "cbuffer F:register(b0){matrix Proj;};Texture2D T:register(t0);"
   "float4 vs(float3 p:P,float4 c:C,out float4 col:C,out float2 uv:U):SV_Position{col=c;float4 o=mul(float4(p,1),Proj);uv=float2(o.x,-o.y)/o.w*.5+.5;return o;}"
   "float4 ps(float4 pos:SV_Position,float4 col:C):SV_Target{return col;}"
   "float4 last(float4 pos:SV_Position,float4 col:C,float2 uv:U):SV_Target{float w,h;T.GetDimensions(w,h);return T.Load(int3(uv*float2(w,h),0));}";
  ID3DBlob *vb,*pb,*lb;
  assert(SUCCEEDED(D3DCompile(src,strlen(src),0,0,0,"vs","vs_5_0",0,0,&vb,0)));
  assert(SUCCEEDED(D3DCompile(src,strlen(src),0,0,0,"ps","ps_5_0",0,0,&pb,0)));
  assert(SUCCEEDED(D3DCompile(src,strlen(src),0,0,0,"last","ps_5_0",0,0,&lb,0)));
  ID3D11VertexShader* vs;ID3D11PixelShader *ps,*last;ID3D11InputLayout* il;
  gameDev->CreateVertexShader(vb->GetBufferPointer(),vb->GetBufferSize(),0,&vs);
  gameDev->CreatePixelShader(pb->GetBufferPointer(),pb->GetBufferSize(),0,&ps);
  gameDev->CreatePixelShader(lb->GetBufferPointer(),lb->GetBufferSize(),0,&last);
  D3D11_INPUT_ELEMENT_DESC ie[2]={{"P",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
                                  {"C",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,12,D3D11_INPUT_PER_VERTEX_DATA,0}};
  gameDev->CreateInputLayout(ie,2,vb->GetBufferPointer(),vb->GetBufferSize(),&il);
  // Quads (two triangles) in camera space: x right, y up, z ahead.
  struct V{float x,y,z,r,g,b,a;};
  auto quad=[](V* o,float x0,float y0,float x1,float y1,float z,float r,float g,float b){
   V q[6]={{x0,y0,z,r,g,b,1},{x0,y1,z,r,g,b,1},{x1,y1,z,r,g,b,1},{x0,y0,z,r,g,b,1},{x1,y1,z,r,g,b,1},{x1,y0,z,r,g,b,1}};
   memcpy(o,q,sizeof(q));};
  V verts[18];
  quad(verts,-1,-1,1,1,10,1,1,1);            // the world: white, 2 UU wide, 10 ahead, in the middle
  quad(verts+6,-1,.5f,1,1,1,1,0,0);          // the HUD: red, the top quarter of the screen (z 1: the same at any depth)
  quad(verts+12,-1,-1,1,1,1,0,0,0);          // the last pass: the whole screen
  D3D11_BUFFER_DESC bd={sizeof(verts),D3D11_USAGE_DEFAULT,D3D11_BIND_VERTEX_BUFFER};D3D11_SUBRESOURCE_DATA sdat={verts};
  ID3D11Buffer* vbuf;assert(SUCCEEDED(gameDev->CreateBuffer(&bd,&sdat,&vbuf)));
  // Proj: x and y over z (90 degrees), depth 0.5, w = z; column-major as HLSL reads it, so Proj[2][3] is float 14.
  float proj[16]={1,0,0,0, 0,1,0,0, 0,0,.5f,0, 0,0,1,0};
  D3D11_BUFFER_DESC cd={sizeof(proj),D3D11_USAGE_DEFAULT,D3D11_BIND_CONSTANT_BUFFER};D3D11_SUBRESOURCE_DATA cdat={proj};
  ID3D11Buffer* cb;assert(SUCCEEDED(gameDev->CreateBuffer(&cd,&cdat,&cb)));
  D3D11_TEXTURE2D_DESC td={320,200,1,1,DXGI_FORMAT_R8G8B8A8_UNORM,{1,0},D3D11_USAGE_DEFAULT,D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE};
  ID3D11Texture2D* scene;assert(SUCCEEDED(gameDev->CreateTexture2D(&td,nullptr,&scene)));
  ID3D11RenderTargetView* sceneRT;ID3D11ShaderResourceView* sceneSRV;
  gameDev->CreateRenderTargetView(scene,nullptr,&sceneRT);gameDev->CreateShaderResourceView(scene,nullptr,&sceneSRV);
  UINT stride=sizeof(V),off=0;D3D11_VIEWPORT vp={0,0,320,200,0,1};
  gameCtx->IASetInputLayout(il);gameCtx->IASetVertexBuffers(0,1,&vbuf,&stride,&off);gameCtx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  gameCtx->VSSetShader(vs,0,0);gameCtx->VSSetConstantBuffers(0,1,&cb);gameCtx->RSSetViewports(1,&vp);
  float black[4]={0,0,0,1};
  // ICBINDx11 can leave the last mesh's indices mapped across the DrawWorld boundary.
  D3D11_BUFFER_DESC idesc={6*sizeof(UINT),D3D11_USAGE_DYNAMIC,D3D11_BIND_INDEX_BUFFER,D3D11_CPU_ACCESS_WRITE};
  ID3D11Buffer *indices,*meshVars,*tileVars;
  assert(SUCCEEDED(gameDev->CreateBuffer(&idesc,nullptr,&indices)));
  gameCtx->IASetIndexBuffer(indices,DXGI_FORMAT_R32_UINT,0);
  cd.ByteWidth=16;assert(SUCCEEDED(gameDev->CreateBuffer(&cd,nullptr,&meshVars)));
  cd.ByteWidth=64;assert(SUCCEEDED(gameDev->CreateBuffer(&cd,nullptr,&tileVars)));
  auto writeIndices=[&](UINT first){
   D3D11_MAPPED_SUBRESOURCE m;
   assert(SUCCEEDED(gameCtx->Map(indices,0,D3D11_MAP_WRITE_DISCARD,0,&m)));
   for(UINT i=0;i<6;i++)((UINT*)m.pData)[i]=first+i;
  };
  auto finishBatch=[&](){gameCtx->Unmap(indices,0);gameCtx->DrawIndexed(6,0,0);};
  ID3D11ShaderResourceView* skin[5];
  const UINT widths[]={256,128,128,64,256},heights[]={256,64,256,64,256};
  for(int i=0;i<5;i++){
   D3D11_TEXTURE2D_DESC d=td;d.Width=widths[i];d.Height=heights[i];
   ID3D11Texture2D* tex;assert(SUCCEEDED(gameDev->CreateTexture2D(&d,nullptr,&tex)));
   assert(SUCCEEDED(gameDev->CreateShaderResourceView(tex,nullptr,&skin[i])));tex->Release();
  }
  void** runtimeTable=*(void***)gameCtx;void* runtimeDraw=runtimeTable[13];  // before any hook
  auto eyeScale=(void(*)(float))GetProcAddress(hook,"hp2vrEyeScale");assert(eyeScale);
  for(int frame=0;frame<12;frame++){
   // The game's runtime rewrites its own table (frame 1) and might point the context back at it (frame 2): the hook stays.
   if(frame==1){DWORD old;VirtualProtect(&runtimeTable[13],8,PAGE_READWRITE,&old);runtimeTable[13]=runtimeDraw;VirtualProtect(&runtimeTable[13],8,old,&old);}
   if(frame==2)*(void***)gameCtx=runtimeTable;
   // A slot we do not hook follows the runtime's table at call time (frame 1 swaps the runtime's topology function).
   if(frame==1){topoReal=runtimeTable[24];DWORD old;VirtualProtect(&runtimeTable[24],8,PAGE_READWRITE,&old);runtimeTable[24]=(void*)topoSpy;VirtualProtect(&runtimeTable[24],8,old,&old);
    gameCtx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);printf("unhooked slot follows the runtime: %d\n",topoCalls);assert(topoCalls==1);
    VirtualProtect(&runtimeTable[24],8,PAGE_READWRITE,&old);runtimeTable[24]=topoReal;VirtualProtect(&runtimeTable[24],8,old,&old);}
   gameCtx->OMSetRenderTargets(1,&sceneRT,nullptr);gameCtx->ClearRenderTargetView(sceneRT,black);
   // The second frame writes Proj the way the renderer does every frame (the first one reads it back).
   if(frame)gameCtx->UpdateSubresource(cb,0,nullptr,proj,0,0);
   stereo(1,2,42+frame);                           // eyes 4 UU apart; the left eye is the game's camera
   gameCtx->PSSetShader(ps,0,0);
   gameCtx->VSSetConstantBuffers(4,1,&meshVars);
   const bool sky=frame==8||frame==10,corona=frame==11;  // 8: by its texture; 10: by its zone; 11: a light twice as far as its corona is drawn
   if(frame>=10)eyeScale(sky?0:.5f);
   if(frame>=8){
    // Match the front sky pattern, then upload an ordinary texture to the same resource.
    unsigned row[256]={};for(int j=0;j<64;j++)row[j+1]=row[j]+int(!(0x780c200144a00330ULL&(1ULL<<j)));
    if(frame!=8)row[1]^=1;
    ID3D11Resource* tex;skin[4]->GetResource(&tex);D3D11_BOX box={0,0,0,256,1,1};
    gameCtx->UpdateSubresource(tex,0,&box,row,sizeof(row),0);tex->Release();
   }
   gameCtx->PSSetShaderResources(0,1,&skin[frame>=8?4:frame>=6?frame-4:frame==3]);
   if(frame==2||frame==3||frame==6||frame==7){
    // Hand, wand, tree or torch flushed by the first HUD request. Its pixels must match the immediate version.
    writeIndices(0);stereo(2,0,0);finishBatch();
    writeIndices(6);finishBatch(); // same buffer reused by the HUD
   }else{
    gameCtx->Draw(6,0);
    if(frame==5){gameCtx->VSSetConstantBuffers(4,1,&tileVars);writeIndices(6);}
    stereo(2,0,0);
    if(frame==4)writeIndices(6); // a new batch started entirely after DrawWorld
    if(frame==4||frame==5)finishBatch();else gameCtx->Draw(6,6);
   }
   ID3D11ShaderResourceView* none=nullptr;
   gameCtx->OMSetRenderTargets(1,&rtv,nullptr);gameCtx->PSSetShaderResources(0,1,&sceneSRV);gameCtx->PSSetShader(last,0,0);gameCtx->Draw(6,12);
   gameCtx->PSSetShaderResources(0,1,&none);
   sc->Present(0,0);
   got=nullptr;for(int i=0;i<50&&!got;i++){got=r.next(dev,ctx,w);if(!got)Sleep(2);}
   if(!got||r.eyes!=2)printf("stereo %d: got %p eyes %d tag %d calls %ld pairFail %ld hooks %ld draw slot %p\n",frame,(void*)got,r.eyes,r.tag,calls(),r.hdr->pairFail,r.hdr->hooks,(*(void***)gameCtx)[13]);
   assert(got&&r.eyes==2&&r.tag==42+frame);
   D3D11_TEXTURE2D_DESC d;got->GetDesc(&d);d.Usage=D3D11_USAGE_STAGING;d.BindFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
   ID3D11Texture2D* st;assert(SUCCEEDED(dev->CreateTexture2D(&d,nullptr,&st)));
   ctx->CopyResource(st,got);D3D11_MAPPED_SUBRESOURCE m;assert(SUCCEEDED(ctx->Map(st,0,D3D11_MAP_READ,0,&m)));
   auto px=[&](int x,int y){return ((unsigned*)m.pData)[y*m.RowPitch/4+x]&0xffffff;};
   // World: left eye x/z in -0.1..0.1 (pixels 144..176); right eye (x-4)/z in -0.5..-0.3 (pixels 80..112).
   // HUD: the top quarter of the view (rows 0..50), full width, not scaled (the engine narrows its canvas instead).
   printf("stereo %d: left %06x %06x right %06x %06x hud %06x %06x below %06x %06x\n",frame,px(160,100),px(96,100),
    px(320+96,100),px(320+160,100),px(150,25),px(320+150,25),px(50,60),px(320+50,60));
   if(px(160,100)!=0xffffff||px(96,100)!=0||px(320+96,100)!=(sky||corona?0:0xffffff)||px(320+160,100)!=(sky?0xffffff:0)||(corona&&px(320+128,100)!=0xffffff)){
    printf("World disparity lost in frame %d\n",frame);return 10;
   }
   assert(px(150,25)==0xff0000&&px(320+150,25)==0xff0000&&px(50,60)==0&&px(320+50,60)==0);
   // The HUD sits 1.5 m away: 3 px right in the left eye (column 1 empty) and 3 px left in the right eye (column 318 empty).
   printf("hud edge: left %06x %06x right %06x %06x\n",px(1,25),px(318,25),px(320+1,25),px(320+318,25));assert(px(1,25)==0&&px(318,25)==0xff0000&&px(320+1,25)==0xff0000&&px(320+318,25)==0);
   ctx->Unmap(st,0);st->Release();
  }
  gameCtx->IASetIndexBuffer(nullptr,DXGI_FORMAT_R32_UINT,0);
  ID3D11Buffer* empty=nullptr;gameCtx->VSSetConstantBuffers(4,1,&empty);
  // The eyes' own pictures: whatever part of the game's wide view they hold and at whatever size, a point of the world and
  // one of the HUD must be seen in the same direction as when each eye had the whole view. HP2VR.exe's own bounds and turn
  // correction are used, and SteamVR's rule: the bounds span the headset's tangents.
  {
   const float raw[2][4]={{-1,.7f,-.7f,.6f},{-.7f,1,-.7f,.6f}},whole[2][4]={{0,0,1,1},{0,0,1,1}};
   const double aspect=1.6,tg=1.2;float box[2][4];eyeBounds(raw,aspect,tg,box);  // 90 degrees asked, widened
   const float wide[16]={float(1/tg),0,0,0, 0,float(aspect/tg),0,0, 0,0,.5f,0, 0,0,1,0};
   TurnPass turn;assert(turn.init(dev));
   ID3D11ShaderResourceView* none=nullptr;gameCtx->PSSetShaderResources(0,1,&none);
   const float points[3][2]={{0,0},{-.5f,-.4f},{.5f,.4f}};const float hudAt[2]={.1125f,-.5625f},half=.0375f;
   // The HUD here is a red sheet over everything that the clip rectangle cuts down to its place, as the renderer clips text.
   D3D11_RASTERIZER_DESC rd={D3D11_FILL_SOLID,D3D11_CULL_NONE};rd.DepthClipEnable=TRUE;rd.ScissorEnable=TRUE;
   ID3D11RasterizerState* clipped;assert(SUCCEEDED(gameDev->CreateRasterizerState(&rd,&clipped)));
   const D3D11_RECT clip={170,170,180,180};gameCtx->RSSetScissorRects(1,&clip);  // hudAt and half in the 320x200 window
   for(auto& p:points){
    double seen[2][2][2][2];  // [whole, own picture][eye][world, HUD][right, up]
    quad(verts,(p[0]-half)*100,(p[1]-half)*100,(p[0]+half)*100,(p[1]+half)*100,100,1,1,1);
    quad(verts+6,-2,-2,2,2,1,1,0,0);
    quad(verts+12,-2,-2,2,2,1,0,0,0);
    for(int own=0;own<2;own++){
     r.hdr->ask=own?eyePictures(raw,tg,box,aspect,640*400):EyePictures{};
     gameCtx->OMSetRenderTargets(1,&sceneRT,nullptr);gameCtx->ClearRenderTargetView(sceneRT,black);
     gameCtx->UpdateSubresource(cb,0,nullptr,wide,0,0);gameCtx->UpdateSubresource(vbuf,0,nullptr,verts,0,0);
     stereo(1,2,90+own);gameCtx->PSSetShader(ps,0,0);gameCtx->Draw(6,0);stereo(2,0,0);
     gameCtx->RSSetState(clipped);gameCtx->Draw(6,6);gameCtx->RSSetState(nullptr);
     gameCtx->OMSetRenderTargets(1,&rtv,nullptr);gameCtx->PSSetShaderResources(0,1,&sceneSRV);gameCtx->PSSetShader(last,0,0);gameCtx->Draw(6,12);
     gameCtx->PSSetShaderResources(0,1,&none);
     UINT n=1;D3D11_VIEWPORT after;gameCtx->RSGetViewports(&n,&after);assert(!memcmp(&after,&vp,sizeof(vp)));  // left as it was
     D3D11_RECT kept={};n=1;gameCtx->RSGetScissorRects(&n,&kept);assert(n==1&&!memcmp(&kept,&clip,sizeof(clip)));
     double shown[2];assert(middle(gameDev,gameCtx,bb,0,320,200,true,shown));  // the window, before it is presented
     sc->Present(0,0);
     got=nullptr;for(int i=0;i<200&&!got;i++){got=r.next(dev,ctx,w);if(!got)Sleep(2);}
     assert(got&&r.eyes==2&&r.tag==90+own);
     const EyePictures& made=r.made;
     // It shows the left eye across its full width, in proportion: 1/(right-left) times larger than the whole view.
     {const float* b=made.box[0];const double big=1/(b[2]-b[0]),u=(.5+p[0]/(2*tg)-b[0])*big,v=(.5-p[1]*aspect/(2*tg)-b[1])*big;
      printf("window: %.3f %.3f, wanted %.3f and %.3f less at most %.3f\n",shown[0],shown[1],u,v,(b[3]-b[1])*big-1);
      assert(fabs(shown[0]-u)<.005&&shown[1]<v+.005&&shown[1]>v-((b[3]-b[1])*big-1)-.005);}
     printf("eye pictures %ux%u of %.3f %.3f %.3f %.3f\n",made.w,made.h,made.box[0][0],made.box[0][1],made.box[0][2],made.box[0][3]);
     if(own)assert(!memcmp(&made,&r.hdr->ask,sizeof(made))&&made.box[0][2]-made.box[0][0]<.9f);
     else assert(made.w==320&&made.h==200&&!memcmp(made.box,whole,sizeof(whole)));
     // Each eye into its own texture and through the turn correction, as in HP2VR.exe.
     D3D11_TEXTURE2D_DESC d;got->GetDesc(&d);d.Width=made.w;d.Height=made.h;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;d.MiscFlags=0;
     ID3D11Texture2D* eyes[2];float uv[2][4];lensBounds(0,box,made.box,uv);turn.reset();
     for(UINT e=0;e<2;e++){assert(SUCCEEDED(dev->CreateTexture2D(&d,nullptr,&eyes[e])));
      D3D11_BOX one={e*made.w,0,0,(e+1)*made.w,made.h,1};ctx->CopySubresourceRegion(eyes[e],0,0,0,0,got,0,&one);}
     for(double yaw:{0.,.05})for(int e=0;e<2;e++)for(int hud=0;hud<2;hud++){
      assert(turn.draw(dev,ctx,eyes,yaw,tg,made.box,uv));
      double at[2];assert(middle(dev,ctx,turn.target[e].Get(),0,made.w,made.h,!hud,at));
      double x=raw[e][0]+(at[0]-uv[e][0])/(uv[e][2]-uv[e][0])*(raw[e][1]-raw[e][0]);
      double y=raw[e][3]-(at[1]-uv[e][1])/(uv[e][3]-uv[e][1])*(raw[e][3]-raw[e][2]);
      // Where it must be: the point itself, the right eye 4 UU to the side, the HUD 1.5 m away; then turned by yaw.
      double wx=hud?hudAt[0]+(e?-1:1)*2/60./1.5:p[0]-(e?.04:0),wy=hud?hudAt[1]:p[1];
      double z=cos(yaw)+sin(yaw)*wx;wx=(cos(yaw)*wx-sin(yaw))/z;wy/=z;
      const double pixel=2*tg/(made.w/(made.box[e][2]-made.box[e][0]));
      printf(" %s eye %d %s yaw %.2f: seen %.4f %.4f, wanted %.4f %.4f (pixel %.4f)\n",own?"own":"whole",e,hud?"hud":"world",yaw,x,y,wx,wy,pixel);
      if(fabs(x-wx)>.6*pixel||fabs(y-wy)>.6*pixel){puts("Direction changed");return 12;}
      if(yaw==0){seen[own][e][hud][0]=x;seen[own][e][hud][1]=y;
       if(own)for(int i=0;i<2;i++)assert(fabs(seen[1][e][hud][i]-seen[0][e][hud][i])<2*tg/320);}
     }
     for(auto t:eyes)t->Release();
    }
   }
   // An impossible request is answered with the whole view.
   r.hdr->ask.box[0][2]=2;stereo(1,2,1);stereo(0,0,0);sc->Present(0,0);got=nullptr;for(int i=0;i<200&&!got;i++){got=r.next(dev,ctx,w);if(!got)Sleep(2);}
   D3D11_TEXTURE2D_DESC d;assert(got);got->GetDesc(&d);assert(d.Width==640&&d.Height==200);
   clipped->Release();r.hdr->ask={};puts("directions OK");
  }
  indices->Release();meshVars->Release();tileVars->Release();for(auto s:skin)s->Release();
  assert(calls()>=6);
  // Proj moved for the right eye, in both layouts: a point 4 UU right of the camera lands where the left eye sees x=0.
  auto shift=(void(*)(float*,float))GetProcAddress(hook,"hp2vrShiftProj");float m1[16],m2[16];
  memcpy(m1,proj,sizeof(proj));shift(m1,4);  // column-major: clip x = x*m[0] + z*m[1]... + m[3]
  assert(m1[3]==-4&&m1[7]==0&&m1[14]==1);
  for(int i=0;i<4;i++)for(int j=0;j<4;j++)m2[i*4+j]=proj[j*4+i];  // row-major copy
  shift(m2,4);assert(m2[12]==-4&&m2[11]==1);
  float ortho[16]={1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};shift(ortho,4);assert(ortho[3]==0&&ortho[12]==0);
  // Stereo frames that draw no world (menus, loading) are single frames and never turn full frames off.
  for(int i=0;i<40;i++){stereo(1,2,7);stereo(0,0,0);}
  for(int i=0;i<40;i++){((void(*)(int))GetProcAddress(hook,"hp2vrStereoNoWorld"))(7);sc->Present(0,0);}
  assert(!r.hdr->pairFail);
  // A frame without stereo afterwards is one eye again.
  stereo(0,0,0);sc->Present(0,0);got=nullptr;for(int i=0;i<50&&!got;i++){got=r.next(dev,ctx,w);if(!got)Sleep(2);}
  assert(got&&r.eyes==1&&r.tag==-1);
  puts("stereo OK");
 }
 // Another window's swap chain is not shared.
 HWND other=CreateWindowExW(0,L"STATIC",L"other",WS_POPUP,0,0,64,64,nullptr,nullptr,nullptr,nullptr);
 sd.OutputWindow=other;sd.BufferDesc.Width=sd.BufferDesc.Height=64;IDXGISwapChain* sc2;
 IDXGIDevice* dxgiDev;gameDev->QueryInterface(__uuidof(IDXGIDevice),(void**)&dxgiDev);IDXGIAdapter* ad;dxgiDev->GetAdapter(&ad);
 IDXGIFactory* f;ad->GetParent(__uuidof(IDXGIFactory),(void**)&f);assert(SUCCEEDED(f->CreateSwapChain(gameDev,&sd,&sc2)));
 sc2->Present(0,0);Sleep(20);assert(!r.next(dev,ctx,w));
 // HP2 Extended's renderer presents linear FP16: the game window's new swap chain is shared in that format.
 rtv->Release();bb->Release();sc->Release();
 sd.OutputWindow=w;sd.BufferDesc.Width=320;sd.BufferDesc.Height=200;sd.BufferDesc.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
 assert(SUCCEEDED(f->CreateSwapChain(gameDev,&sd,&sc)));
 sc->GetBuffer(0,__uuidof(ID3D11Texture2D),(void**)&bb);gameDev->CreateRenderTargetView(bb,nullptr,&rtv);
 float half[4]={.25f,.5f,1,1};gameCtx->ClearRenderTargetView(rtv,half);sc->Present(0,0);
 got=nullptr;for(int i=0;i<50&&!got;i++){got=r.next(dev,ctx,w);if(!got)Sleep(2);}
 assert(got);D3D11_TEXTURE2D_DESC d16;got->GetDesc(&d16);assert(d16.Format==DXGI_FORMAT_R16G16B16A16_FLOAT&&d16.Width==640);
 puts("fp16 shared");
 // No engine in this process: no engine hooks, so HP2VR.exe would not ask for full frames.
 assert(r.hdr->hooks==8&&!r.fullFrames());  // 8: the context hooks; the engine ones are missing
 // The view packet VRLink sends (UnrealScript floats, then the frame id), and what turns full frames off.
 auto parse=(int(*)(const char*,float*))GetProcAddress(hook,"hp2vrParseView");assert(parse);float v[2];
 assert(parse("VIEW 120.500000 -33.250000 48.000000 -512 16384 0 1.920000 104.000000 17",v)&&v[0]==1.92f&&v[1]==16384);
 assert(parse("VIEW 0",v)&&v[0]==0);
 assert(parse("VIEW 1 2 3 0 0 0 50 104 17",v)&&v[0]==0);  // an eye 50 UU from the head is no eye
 assert(!parse("VR2 1 2",v));
 // A candle flame, drawn 32 UU nearer than it is: whatever its distance, both eyes must see it at its real depth
 // (disparity = scale/drawn depth), ahead of the camera and in front of its candle. Not so before: at 33 UU it was seen at 1.
 auto flame=(float(*)(float*))GetProcAddress(hook,"hp2vrSpriteDepth");assert(flame);
 const float reals[]={2,20,31,32,33,48,64,100,900};
 for(float real:reals){
  float z=real-32,depth=flame(&z),scale=z/depth;
  assert(fabs(scale/z-1/real)<1e-5&&z>0&&z<real&&(real<64||z==real-32));
 }
 puts("flame depth OK");
 // HUD region: 4:3 in the middle; at 16:9 with 104 degrees asked (124 drawn) about 41% across and 55% up.
 auto region=(void(*)(int,int,float,int*,int*))GetProcAddress(hook,"hp2vrHudRegion");assert(region);int nx,ny;
 region(1920,1080,104,&nx,&ny);printf("hud region %dx%d\n",nx,ny);
 assert(fabs(nx-1920*.50/(tan(52*3.14159265/180)*1920/1080*.75))<=1&&fabs(double(nx)/ny-.50/.375)<.01);
 region(1920,1080,20,&nx,&ny);assert(nx==1920&&ny==1080);  // a narrow view keeps the whole canvas
 puts("hook OK");
 return 0;
}
