#pragma once
#include <dxgi1_2.h>
#include <d3dcompiler.h>
#pragma comment(lib,"user32.lib")

struct TestWindow {
 HWND hwnd{};
 TestWindow(){
  RECT r{0,0,320,240};
  AdjustWindowRect(&r,WS_OVERLAPPEDWINDOW,FALSE);
  hwnd=CreateWindowExW(0,L"STATIC",L"vkbdiag",WS_OVERLAPPEDWINDOW|WS_VISIBLE,
      CW_USEDEFAULT,CW_USEDEFAULT,r.right-r.left,r.bottom-r.top,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
 }
 ~TestWindow(){if(hwnd)DestroyWindow(hwnd);}
 static void pump(){
  MSG m{};
  while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){TranslateMessage(&m);DispatchMessageW(&m);}
 }
};
namespace runtime_probe {
inline int windowTest(){
 TestWindow w;
 UINT frames=0;
 const char* step="Setup";
 ComPtr<ID3D11Device> dev;
 ComPtr<ID3D11DeviceContext> ctx;
 auto check=[](HRESULT hr){if(hr!=S_OK)throw hr;};
 HRESULT result=S_OK;
 try{
  auto factoryFn=entry<decltype(&CreateDXGIFactory1)>(LoadLibraryExW(L"dxgi.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32),"CreateDXGIFactory1");
  auto create=entry<decltype(&D3D11CreateDevice)>(LoadLibraryExW(L"d3d11.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32),"D3D11CreateDevice");
  auto compile=entry<decltype(&D3DCompile)>(LoadLibraryExW(L"d3dcompiler_47.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32),"D3DCompile");
  if(!w.hwnd||!factoryFn||!create||!compile)throw E_FAIL;
  ComPtr<IDXGIFactory2> factory;
  check(factoryFn(IID_PPV_ARGS(factory.GetAddressOf())));
  for(UINT i=0;;++i){
   ComPtr<IDXGIAdapter1> a;
   check(factory->EnumAdapters1(i,&a));
   DXGI_ADAPTER_DESC1 desc{};
   check(a->GetDesc1(&desc));
   if(desc.VendorId!=0x1af4||(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE))continue;
   check(create(a.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                nullptr,0,D3D11_SDK_VERSION,&dev,nullptr,&ctx));
   break;
  }
  DXGI_SWAP_CHAIN_DESC1 sc{};
  sc.Width=320;sc.Height=240;sc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
  sc.SampleDesc.Count=1;sc.BufferCount=2;sc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
  sc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
  ComPtr<IDXGISwapChain1> chain;
  check(factory->CreateSwapChainForHwnd(dev.Get(),w.hwnd,&sc,nullptr,nullptr,&chain));
  ComPtr<ID3D11Texture2D> back,read;
  check(chain->GetBuffer(0,IID_PPV_ARGS(back.GetAddressOf())));
  ComPtr<ID3D11RenderTargetView> view;
  check(dev->CreateRenderTargetView(back.Get(),nullptr,&view));
  D3D11_TEXTURE2D_DESC td{};
  back->GetDesc(&td);td.Usage=D3D11_USAGE_STAGING;td.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
  td.BindFlags=td.MiscFlags=0;
  check(dev->CreateTexture2D(&td,nullptr,&read));
  const char src[]=
   "float4 vs(uint i:SV_VertexID):SV_Position{"
   "return float4(i==0?-.8:i==1?0:.8,i==1?.8:-.8,0,1);}"
   "float4 ps():SV_Target{return float4(0,1,0,1);}";
  ComPtr<ID3DBlob> v,p;
  check(compile(src,sizeof(src)-1,nullptr,nullptr,nullptr,"vs","vs_4_0",0,0,&v,nullptr));
  check(compile(src,sizeof(src)-1,nullptr,nullptr,nullptr,"ps","ps_4_0",0,0,&p,nullptr));
  ComPtr<ID3D11VertexShader> vs;
  ComPtr<ID3D11PixelShader> ps;
  check(dev->CreateVertexShader(v->GetBufferPointer(),v->GetBufferSize(),nullptr,&vs));
  check(dev->CreatePixelShader(p->GetBufferPointer(),p->GetBufferSize(),nullptr,&ps));
  ctx->VSSetShader(vs.Get(),nullptr,0);ctx->PSSetShader(ps.Get(),nullptr,0);
  ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  D3D11_VIEWPORT vp{0,0,320,240,0,1};
  ctx->RSSetViewports(1,&vp);
  for(;frames<5;++frames){
   step="Clear";
   TestWindow::pump();
   const float blue[]={0,0,1,1};
   ctx->OMSetRenderTargets(1,view.GetAddressOf(),nullptr);
   ctx->ClearRenderTargetView(view.Get(),blue);
   step="Draw";
   ctx->Draw(3,0);
   check(dev->GetDeviceRemovedReason());
   step="CopyResource";
   ctx->CopyResource(read.Get(),back.Get());
   check(dev->GetDeviceRemovedReason());
   D3D11_MAPPED_SUBRESOURCE m{};
   step="Map";
   check(ctx->Map(read.Get(),0,D3D11_MAP_READ,0,&m));
   if(!m.pData){ctx->Unmap(read.Get(),0);throw E_FAIL;}
   step="Readback";
   auto pixel=[&](UINT x,UINT y){return reinterpret_cast<const UINT*>(static_cast<const BYTE*>(m.pData)+size_t(y)*m.RowPitch)[x];};
   bool ok=pixel(160,120)==0xff00ff00u&&pixel(2,2)==0xff0000ffu;
   ctx->Unmap(read.Get(),0);
   if(!ok)throw E_FAIL;
   step="Present";
   check(chain->Present(0,0));
   check(dev->GetDeviceRemovedReason());
  }
 }catch(const HRESULT& hr){result=hr;}
 if(result==S_OK)step="Done";
 bool umd=GetModuleHandleW(L"vkbase_d3d11.dll")!=nullptr;
 bool warp=GetModuleHandleW(L"d3d10warp.dll")!=nullptr;
 printf("{\"result\":\"0x%08lx\",\"step\":\"%s\",\"presents\":%u,\"umdLoaded\":%s,\"warpLoaded\":%s}\n",
        ULONG(result),step,frames,umd?"true":"false",warp?"true":"false");
 return result==S_OK&&frames==5&&umd&&!warp?0:1;
}
}
