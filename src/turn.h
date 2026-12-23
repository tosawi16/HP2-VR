#pragma once
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cmath>
#include "openvr.h"
#include "sharedframe.h"
#pragma comment(lib,"d3dcompiler.lib")

// Radians drawn past each side of what a lens shows, for turnAngle. Poses are sent predicted, so it only has to cover
// what the prediction missed; HP2VR.log's "turn" says how much of it is used.
const double turnSpare=.08,turnEdge=.006;

// What hp2vrhook.dll is to draw for each eye: the part of the game's wide picture (tangent across its half width) that the
// lens shows (box) and turnSpare more to the sides, on about this many pixels.
inline EyePictures eyePictures(const float raw[2][4],double tangent,const float box[2][4],double aspect,double pixels){
 EyePictures p={};double shape=0;
 for(int e=0;e<2;e++){
  float* b=p.box[e];
  b[0]=float(fmax(0.,.5+tan(atan(raw[e][0])-turnSpare-turnEdge)/(2*tangent)));
  b[2]=float(fmin(1.,.5+tan(atan(raw[e][1])+turnSpare+turnEdge)/(2*tangent)));
  b[1]=fmaxf(0,box[e][1]);b[3]=fminf(1,box[e][3]);
  shape=fmax(shape,(b[2]-b[0])*aspect/(b[3]-b[1]));
 }
 p.w=unsigned(sqrt(pixels*shape)/8+.5)*8;p.h=unsigned(sqrt(pixels/shape)/8+.5)*8;
 return p;
}

// Each lens crop inside its eye texture: box, below the top rows (the frame tag's, 0 without one), taken from the wide picture to the part the texture holds.
inline void lensBounds(double top,const float box[2][4],const float part[2][4],float uv[2][4]){
 for(int e=0;e<2;e++)for(int i=0;i<4;i++){
  const float a=part[e][i&1],z=part[e][2+(i&1)];const double v=i&1?top+(1-top)*box[e][i]:box[e][i];
  uv[e][i]=float(fmin(1.,fmax(0.,(v-a)/(z-a))));
 }
}

// Each eye's picture (part of the wide one) has horizontal pixels outside its lens crop.
// Rotate the visible rays into that margin before SteamVR crops the image.
// Report only the yaw actually applied, leaving residual motion to SteamVR.
inline double turnAngle(const vr::HmdMatrix34_t& from,const vr::HmdMatrix34_t& to,
                        double tangent,const float raw[2][4],const float part[2][4]){
 double x=0,z=0;
 for(int i=0;i<3;i++){
  x-=from.m[i][0]*to.m[i][2];
  z+=from.m[i][2]*to.m[i][2];
 }
 if(!(z>.85))return 0;
 // Ease into correction around the old 0.2 degree cut-off. No step in
 // the submitted pose, and never amplify a change in the measured yaw.
 constexpr double low=.00175,high=.00525;
 double a=fabs(atan2(x,z));
 if(a<=low)return 0;
 double corrected=a<high?(a-low)*(a-low)/(2*(high-low)):a-(low+high)*.5;
 double limit=.18;
 for(int e=0;e<2;e++)limit=fmin(limit,(x>0?atan(tangent*(2*part[e][2]-1))-atan(raw[e][1])
                                         :atan(raw[e][0])-atan(tangent*(2*part[e][0]-1)))-turnEdge);
 return limit>0?copysign(fmin(limit,corrected),x):0;
}
inline vr::HmdMatrix34_t turnPose(const vr::HmdMatrix34_t& from,double yaw){
 auto m=from;
 for(int i=0;i<3;i++){
  m.m[i][0]=float(cos(yaw)*from.m[i][0]+sin(yaw)*from.m[i][2]);
  m.m[i][2]=float(cos(yaw)*from.m[i][2]-sin(yaw)*from.m[i][0]);
 }
 return m;
}

struct TurnPass {
 template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
 Ptr<ID3D11VertexShader> vs;
 Ptr<ID3D11PixelShader> ps;
 Ptr<ID3D11SamplerState> clamp;
 Ptr<ID3D11Buffer> constants;
 Ptr<ID3D11ShaderResourceView> source[2];
 Ptr<ID3D11Texture2D> target[2];
 Ptr<ID3D11RenderTargetView> view[2];
 bool enabled=false;
 bool init(ID3D11Device* dev){
  const char* shader=R"(
   Texture2D src:register(t0); SamplerState samp:register(s0);
   cbuffer Turn:register(b0){float2 invSize; float left; float span; float centerY; float sn; float cs;};
   float4 vert(uint i:SV_VertexID):SV_Position{
    return float4(i==1?3:-1,i==2?-3:1,0,1);
   }
   float4 pixel(float4 pos:SV_Position):SV_Target{
    float2 uv=pos.xy*invSize;
    float x=left+uv.x*span;
    float z=max(.01,cs-sn*x);
    float2 old=float2(((cs*x+sn)/z-left)/span,centerY+(uv.y-centerY)/z);
    return src.SampleLevel(samp,old,0);
   })";
  Ptr<ID3DBlob> v,p;
  if(FAILED(D3DCompile(shader,strlen(shader),nullptr,nullptr,nullptr,"vert","vs_4_0",0,0,&v,nullptr))||
     FAILED(D3DCompile(shader,strlen(shader),nullptr,nullptr,nullptr,"pixel","ps_4_0",0,0,&p,nullptr)))return false;
  D3D11_BUFFER_DESC bd={32,D3D11_USAGE_DEFAULT,D3D11_BIND_CONSTANT_BUFFER};
  D3D11_SAMPLER_DESC sd={};sd.Filter=D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
  sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;sd.ComparisonFunc=D3D11_COMPARISON_NEVER;
  enabled=SUCCEEDED(dev->CreateVertexShader(v->GetBufferPointer(),v->GetBufferSize(),nullptr,&vs))&&
          SUCCEEDED(dev->CreatePixelShader(p->GetBufferPointer(),p->GetBufferSize(),nullptr,&ps))&&
          SUCCEEDED(dev->CreateSamplerState(&sd,&clamp))&&SUCCEEDED(dev->CreateBuffer(&bd,nullptr,&constants));
  return enabled;
 }
 void reset(){
  for(int e=0;e<2;e++){source[e].Reset();view[e].Reset();target[e].Reset();}
 }
 // On the companion's private context. No second world render or GPU readback.
 // part: what of the wide picture each eye texture holds; uv: each lens crop inside its texture.
 bool draw(ID3D11Device* dev,ID3D11DeviceContext* ctx,ID3D11Texture2D* eyes[2],
           double yaw,double tangent,const float part[2][4],const float uv[2][4]){
  if(!enabled||!eyes[0]||!eyes[1])return false;
  D3D11_TEXTURE2D_DESC d;eyes[0]->GetDesc(&d);
  if(!target[0]){
   d.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
   for(int e=0;e<2;e++){
    if(FAILED(dev->CreateShaderResourceView(eyes[e],nullptr,&source[e]))||
       FAILED(dev->CreateTexture2D(&d,nullptr,&target[e]))||
       FAILED(dev->CreateRenderTargetView(target[e].Get(),nullptr,&view[e]))){
     reset();enabled=false;return false;
    }
   }
  }
  // Keep the same two compositor textures across the entire turn. Refresh
  // both even on a straight frame so neither can retain a previous view.
  if(yaw==0){
   for(int e=0;e<2;e++)ctx->CopyResource(target[e].Get(),eyes[e]);
   return true;
  }
  ctx->IASetInputLayout(nullptr);ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  ctx->VSSetShader(vs.Get(),nullptr,0);ctx->PSSetShader(ps.Get(),nullptr,0);
  ctx->PSSetConstantBuffers(0,1,constants.GetAddressOf());ctx->PSSetSamplers(0,1,clamp.GetAddressOf());
  for(int e=0;e<2;e++){
   const float args[8]={1.f/d.Width,1.f/d.Height,float(tangent*(2*part[e][0]-1)),float(2*tangent*(part[e][2]-part[e][0])),
                        float((.5-part[e][1])/(part[e][3]-part[e][1])),float(sin(yaw)),float(cos(yaw))};
   ctx->UpdateSubresource(constants.Get(),0,nullptr,args,0,0);
   float x=fmaxf(0,floorf(uv[e][0]*d.Width)-2),end=fminf(float(d.Width),ceilf(uv[e][2]*d.Width)+2);
   D3D11_VIEWPORT vp={x,0,end-x,float(d.Height),0,1};ctx->RSSetViewports(1,&vp);
   ctx->OMSetRenderTargets(1,view[e].GetAddressOf(),nullptr);
   ctx->PSSetShaderResources(0,1,source[e].GetAddressOf());ctx->Draw(3,0);
  }
  ID3D11ShaderResourceView* none=nullptr;
  ctx->PSSetShaderResources(0,1,&none);ctx->OMSetRenderTargets(0,nullptr,nullptr);
  return true;
 }
};
