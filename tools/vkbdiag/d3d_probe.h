#pragma once
#include <d3d11.h>
#include <wrl/client.h>

namespace runtime_probe {
using Microsoft::WRL::ComPtr;
template<class T> T entry(HMODULE module,const char* name){
 FARPROC addr=module?GetProcAddress(module,name):nullptr;
 T fn{};
 memcpy(&fn,&addr,sizeof fn);
 return fn;
}
inline int run(){
 auto factoryFn=entry<decltype(&CreateDXGIFactory1)>(LoadLibraryExW(L"dxgi.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32),"CreateDXGIFactory1");
 auto create=entry<decltype(&D3D11CreateDevice)>(LoadLibraryExW(L"d3d11.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32),"D3D11CreateDevice");
 ComPtr<IDXGIFactory1> factory;
 HRESULT hr=factoryFn&&create?factoryFn(IID_PPV_ARGS(factory.GetAddressOf())):E_NOINTERFACE;
 if(SUCCEEDED(hr)){
  for(UINT i=0;;++i){
   ComPtr<IDXGIAdapter1> adapter;
   hr=factory->EnumAdapters1(i,&adapter);
   if(FAILED(hr))break;
   DXGI_ADAPTER_DESC1 desc{};
   if(FAILED(adapter->GetDesc1(&desc))||desc.VendorId!=0x1af4||
      (desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE))continue;
   ComPtr<ID3D11Device> dev;
   ComPtr<ID3D11DeviceContext> context;
   D3D_FEATURE_LEVEL level{};
   hr=create(adapter.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
             nullptr,0,D3D11_SDK_VERSION,&dev,&level,&context);
   HRESULT result=hr;
   bool flushed=false;
   if(SUCCEEDED(hr)){
    D3D11_TEXTURE2D_DESC td{};
    td.Width=td.Height=64;td.ArraySize=td.MipLevels=td.SampleDesc.Count=1;
    td.Format=DXGI_FORMAT_B8G8R8A8_UNORM;td.BindFlags=D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11RenderTargetView> view;
    result=dev->CreateTexture2D(&td,nullptr,&texture);
    if(SUCCEEDED(result))result=dev->CreateRenderTargetView(texture.Get(),nullptr,&view);
    if(SUCCEEDED(result)){
     const FLOAT color[]={0.25f,0.5f,0.75f,1.f};
     context->ClearRenderTargetView(view.Get(),color);
     context->Flush();
     flushed=true;
     result=dev->GetDeviceRemovedReason();
    }
   }
   bool umd=GetModuleHandleW(L"vkbase_d3d11.dll")!=nullptr;
   bool warp=GetModuleHandleW(L"d3d10warp.dll")!=nullptr;
   printf("{\"description\":\"");
   for(auto ch:desc.Description){if(!ch)break;printf("\\u%04x",unsigned(ch));}
   printf("\",\"luid\":\"%08lx%08lx\",\"featureLevel\":\"0x%04x\",\"createHr\":\"0x%08lx\","
          "\"umdLoaded\":%s,\"warpLoaded\":%s,\"clearFlushed\":%s,\"rtvOrDeviceStatusHr\":\"0x%08lx\"}\n",
          ULONG(desc.AdapterLuid.HighPart),desc.AdapterLuid.LowPart,UINT(level),ULONG(hr),
          umd?"true":"false",warp?"true":"false",flushed?"true":"false",ULONG(result));
   return SUCCEEDED(result)&&umd&&!warp?0:1;
  }
 }
 printf("{\"enumerationHr\":\"0x%08lx\"}\n",ULONG(hr));
 return 1;
}
}
