#pragma once
// Windows Graphics Capture of the game window: frames arrive as GPU textures on our own device, only when the window
// changed, and also across GPUs (a hybrid laptop's screen hangs off the integrated GPU; Desktop Duplication fails there).
#include <unknwn.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
struct WindowCapture{
 winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool pool{nullptr};
 winrt::Windows::Graphics::Capture::GraphicsCaptureSession session{nullptr};
 winrt::Windows::Graphics::Capture::Direct3D11CaptureFrame frame{nullptr};
 winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice d3d{nullptr};
 winrt::Windows::Graphics::SizeInt32 size{};
 HWND window=nullptr;
 bool start(ID3D11Device* dev,HWND w){
  namespace G=winrt::Windows::Graphics;
  stop();
  try{
   G::Capture::GraphicsCaptureItem item{nullptr};
   auto interop=winrt::get_activation_factory<G::Capture::GraphicsCaptureItem,IGraphicsCaptureItemInterop>();
   winrt::check_hresult(interop->CreateForWindow(w,winrt::guid_of<G::Capture::IGraphicsCaptureItem>(),winrt::put_abi(item)));
   winrt::com_ptr<IDXGIDevice> dxgi;winrt::check_hresult(dev->QueryInterface(IID_PPV_ARGS(dxgi.put())));
   winrt::com_ptr<::IInspectable> inspect;winrt::check_hresult(CreateDirect3D11DeviceFromDXGIDevice(dxgi.get(),inspect.put()));
   d3d=inspect.as<G::DirectX::Direct3D11::IDirect3DDevice>();
   size=item.Size();
   pool=G::Capture::Direct3D11CaptureFramePool::CreateFreeThreaded(d3d,G::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,2,size);
   session=pool.CreateCaptureSession(item);
   try{session.IsCursorCaptureEnabled(false);}catch(...){}
   try{session.IsBorderRequired(false);}catch(...){}  // Windows 11; Windows 10 draws a yellow frame on the screen only
   session.StartCapture();
   window=w;return true;
  }catch(...){stop();return false;}
 }
 void stop(){
  frame=nullptr;
  if(session)session.Close();
  if(pool)pool.Close();
  session=nullptr;pool=nullptr;window=nullptr;
 }
 // The newest window image (valid until the next call), or null when nothing new arrived.
 ID3D11Texture2D* next(){
  if(frame){frame.Close();frame=nullptr;}
  if(!pool)return nullptr;
  try{
   for(auto f=pool.TryGetNextFrame();f;f=pool.TryGetNextFrame()){if(frame)frame.Close();frame=f;}
   if(!frame)return nullptr;
   if(frame.ContentSize()!=size){
    size=frame.ContentSize();
    pool.Recreate(d3d,winrt::Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,2,size);
   }
   auto access=frame.Surface().as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
   winrt::com_ptr<ID3D11Texture2D> t;
   winrt::check_hresult(access->GetInterface(IID_PPV_ARGS(t.put())));
   return t.get();  // the frame keeps the texture alive until it is closed
  }catch(...){stop();return nullptr;}
 }
};
