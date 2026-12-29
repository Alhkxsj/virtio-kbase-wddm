#pragma once
#include <d3d11.h>
#include <dxgi1_2.h>
#include <d2d1_1.h>
#include <dwrite.h>
#include <wrl/client.h>
#include <cstdint>
#include <cstdio>

namespace runtime_probe {

using D2D1CreateFactoryFn = HRESULT (WINAPI*)(
 D2D1_FACTORY_TYPE factoryType,
 REFIID riid,
 const D2D1_FACTORY_OPTIONS* pFactoryOptions,
 void** ppIFactory);

using DWriteCreateFactoryFn = HRESULT (WINAPI*)(
 DWRITE_FACTORY_TYPE factoryType,
 REFIID iid,
 IUnknown** factory);

inline bool findMaliAdapter(IDXGIFactory2* factory, IDXGIAdapter1** outAdapter){
 if(!factory||!outAdapter)return false;
 *outAdapter=nullptr;
 for(UINT i=0;;++i){
  ComPtr<IDXGIAdapter1> a;
  if(FAILED(factory->EnumAdapters1(i,&a))||!a)return false;
  DXGI_ADAPTER_DESC1 desc{};
  if(FAILED(a->GetDesc1(&desc)))return false;
  if(desc.VendorId!=0x1af4||(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE))continue;
  *outAdapter=a.Detach();
  return true;
 }
}

inline int d2dTest(){
 ModuleGuard dxgiMod(L"dxgi.dll");
 ModuleGuard d3d11Mod(L"d3d11.dll");
 ModuleGuard d2d1Mod(L"d2d1.dll");
 ModuleGuard dwriteMod(L"dwrite.dll");
 TestWindow w;
 UINT presents=0;
 uint32_t bgPx=0,redPx=0,greenPx=0;
 UINT litTextPixels=0;
 bool umd=false,warp=false;
 const char* step="Setup";
 HRESULT result=S_OK;
 auto check=[](HRESULT hr){if(FAILED(hr))throw hr;};
 try{
  auto factoryFn=entry<decltype(&CreateDXGIFactory1)>(dxgiMod.mod,"CreateDXGIFactory1");
  auto createDev=entry<decltype(&D3D11CreateDevice)>(d3d11Mod.mod,"D3D11CreateDevice");
  auto createD2d=entry<D2D1CreateFactoryFn>(d2d1Mod.mod,"D2D1CreateFactory");
  auto createDw=entry<DWriteCreateFactoryFn>(dwriteMod.mod,"DWriteCreateFactory");
  if(!w.hwnd||!factoryFn||!createDev||!createD2d||!createDw)throw E_FAIL;

  ComPtr<IDXGIFactory2> factory;
  check(factoryFn(IID_PPV_ARGS(factory.GetAddressOf())));
  if(!factory)throw E_FAIL;

  ComPtr<IDXGIAdapter1> adapter;
  if(!findMaliAdapter(factory.Get(),adapter.GetAddressOf())||!adapter)throw DXGI_ERROR_NOT_FOUND;

  step="CreateD3D11Device";
  ComPtr<ID3D11Device> dev;
  ComPtr<ID3D11DeviceContext> ctx;
  check(createDev(adapter.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                  nullptr,0,D3D11_SDK_VERSION,&dev,nullptr,&ctx));
  if(!dev||!ctx)throw E_FAIL;

  step="CreateSwapChain";
  DXGI_SWAP_CHAIN_DESC1 sc{};
  sc.Width=320;
  sc.Height=240;
  sc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
  sc.SampleDesc.Count=1;
  sc.BufferCount=2;
  sc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
  sc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
  ComPtr<IDXGISwapChain1> chain;
  check(factory->CreateSwapChainForHwnd(dev.Get(),w.hwnd,&sc,nullptr,nullptr,&chain));
  if(!chain)throw E_FAIL;

  step="CreateD2D1";
  ComPtr<IDXGIDevice> dxgiDev;
  check(dev.As(&dxgiDev));
  if(!dxgiDev)throw E_FAIL;

  ComPtr<ID2D1Factory1> d2dFactory;
  D2D1_FACTORY_OPTIONS opts{};
  check(createD2d(D2D1_FACTORY_TYPE_SINGLE_THREADED,__uuidof(ID2D1Factory1),&opts,
                  reinterpret_cast<void**>(d2dFactory.GetAddressOf())));
  if(!d2dFactory)throw E_FAIL;

  ComPtr<ID2D1Device> d2dDev;
  check(d2dFactory->CreateDevice(dxgiDev.Get(),&d2dDev));
  if(!d2dDev)throw E_FAIL;

  ComPtr<ID2D1DeviceContext> d2dCtx;
  check(d2dDev->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,&d2dCtx));
  if(!d2dCtx)throw E_FAIL;

  step="CreateDWrite";
  ComPtr<IDWriteFactory> dwFactory;
  check(createDw(DWRITE_FACTORY_TYPE_SHARED,__uuidof(IDWriteFactory),
                 reinterpret_cast<IUnknown**>(dwFactory.GetAddressOf())));
  if(!dwFactory)throw E_FAIL;

  ComPtr<IDWriteTextFormat> textFmt;
  check(dwFactory->CreateTextFormat(L"Segoe UI",nullptr,DWRITE_FONT_WEIGHT_BOLD,
                                    DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,
                                    28.0f,L"en-us",textFmt.GetAddressOf()));
  if(!textFmt)throw E_FAIL;

  const wchar_t label[]=L"MALI D2D1";
  ComPtr<IDWriteTextLayout> textLayout;
  check(dwFactory->CreateTextLayout(label,static_cast<UINT32>(_countof(label)-1),
                                    textFmt.Get(),280.0f,80.0f,textLayout.GetAddressOf()));
  if(!textLayout)throw E_FAIL;

  ComPtr<ID2D1SolidColorBrush> redBrush,greenBrush,whiteBrush;
  const D2D1_COLOR_F redCol{1.0f,0.0f,0.0f,1.0f};
  const D2D1_COLOR_F greenCol{0.0f,1.0f,0.0f,1.0f};
  const D2D1_COLOR_F whiteCol{1.0f,1.0f,1.0f,1.0f};
  check(d2dCtx->CreateSolidColorBrush(&redCol,nullptr,redBrush.GetAddressOf()));
  check(d2dCtx->CreateSolidColorBrush(&greenCol,nullptr,greenBrush.GetAddressOf()));
  check(d2dCtx->CreateSolidColorBrush(&whiteCol,nullptr,whiteBrush.GetAddressOf()));
  if(!redBrush||!greenBrush||!whiteBrush)throw E_FAIL;

  step="CreateTargets";
  ComPtr<ID3D11Texture2D> back;
  check(chain->GetBuffer(0,IID_PPV_ARGS(back.GetAddressOf())));
  if(!back)throw E_FAIL;

  ComPtr<IDXGISurface> surface;
  check(back.As(&surface));
  if(!surface)throw E_FAIL;

  D2D1_BITMAP_PROPERTIES1 bp{};
  bp.pixelFormat.format=DXGI_FORMAT_B8G8R8A8_UNORM;
  bp.pixelFormat.alphaMode=D2D1_ALPHA_MODE_PREMULTIPLIED;
  bp.dpiX=96.0f;
  bp.dpiY=96.0f;
  bp.bitmapOptions=D2D1_BITMAP_OPTIONS_TARGET|D2D1_BITMAP_OPTIONS_CANNOT_DRAW;
  ComPtr<ID2D1Bitmap1> target;
  check(d2dCtx->CreateBitmapFromDxgiSurface(surface.Get(),&bp,&target));
  if(!target)throw E_FAIL;
  d2dCtx->SetTarget(target.Get());

  D3D11_TEXTURE2D_DESC td{};
  back->GetDesc(&td);
  td.Usage=D3D11_USAGE_STAGING;
  td.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
  td.BindFlags=0;
  td.MiscFlags=0;
  ComPtr<ID3D11Texture2D> staging;
  check(dev->CreateTexture2D(&td,nullptr,&staging));
  if(!staging)throw E_FAIL;

  const D2D1_COLOR_F blueCol{0.0f,0.0f,1.0f,1.0f};
  const D2D1_RECT_F redRect{20.0f,20.0f,140.0f,120.0f};
  const D2D1_ROUNDED_RECT greenRounded{{160.0f,20.0f,300.0f,120.0f},14.0f,14.0f};
  const D2D1_POINT_2F textOrigin{20.0f,140.0f};

  for(UINT f=0;f<3;++f){
   TestWindow::pump();
   step="DrawD2D1";
   d2dCtx->BeginDraw();
   d2dCtx->Clear(&blueCol);
   d2dCtx->FillRectangle(&redRect,redBrush.Get());
   d2dCtx->FillRoundedRectangle(&greenRounded,greenBrush.Get());
   d2dCtx->DrawTextLayout(textOrigin,textLayout.Get(),whiteBrush.Get(),D2D1_DRAW_TEXT_OPTIONS_NONE);
   check(d2dCtx->EndDraw(nullptr,nullptr));
   check(dev->GetDeviceRemovedReason());

   step="Readback";
   ctx->CopyResource(staging.Get(),back.Get());
   check(dev->GetDeviceRemovedReason());
   D3D11_MAPPED_SUBRESOURCE mapped{};
   check(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped));
   if(!mapped.pData||mapped.RowPitch<320u*4u){
    ctx->Unmap(staging.Get(),0);
    throw E_FAIL;
   }
   auto pixel=[&](UINT x,UINT y){
    const auto* row=reinterpret_cast<const uint32_t*>(
     static_cast<const uint8_t*>(mapped.pData)+size_t(y)*size_t(mapped.RowPitch));
    return row[x];
   };
   bgPx=pixel(5,5);
   redPx=pixel(80,70);
   greenPx=pixel(230,70);
   UINT lit=0;
   for(UINT y=140;y<220;++y){
    for(UINT x=20;x<300;++x){
     const uint32_t px=pixel(x,y);
     const uint32_t r=(px>>16)&0xffu;
     const uint32_t g=(px>>8)&0xffu;
     if(r>=32u&&g>=32u)++lit;
    }
   }
   litTextPixels=lit;
   ctx->Unmap(staging.Get(),0);

   auto chan=[](uint32_t px,UINT shift){return (px>>shift)&0xffu;};
   const bool bgOk=chan(bgPx,0)>=245u&&chan(bgPx,8)<=10u&&chan(bgPx,16)<=10u;
   const bool redOk=chan(redPx,16)>=245u&&chan(redPx,8)<=10u&&chan(redPx,0)<=10u;
   const bool greenOk=chan(greenPx,8)>=245u&&chan(greenPx,16)<=10u&&chan(greenPx,0)<=10u;
   const bool textOk=litTextPixels>=20u;
   if(!bgOk||!redOk||!greenOk||!textOk)throw E_FAIL;

   step="Present";
   check(chain->Present(0,0));
   check(dev->GetDeviceRemovedReason());
   ++presents;
  }
  d2dCtx->SetTarget(nullptr);
  umd=GetModuleHandleW(L"vkbase_d3d11.dll")!=nullptr;
  warp=GetModuleHandleW(L"d3d10warp.dll")!=nullptr;
 }catch(const HRESULT& hr){result=hr;}
 if(result==S_OK)step="Done";
 if(!umd)umd=GetModuleHandleW(L"vkbase_d3d11.dll")!=nullptr;
 if(!warp)warp=GetModuleHandleW(L"d3d10warp.dll")!=nullptr;
 const bool pass=result==S_OK&&presents==3&&litTextPixels>=20u&&umd&&!warp;
 printf("{\"d2dTest\":%s,\"hr\":\"0x%08lx\",\"step\":\"%s\",\"presents\":%u,"
        "\"bg\":\"0x%08x\",\"red\":\"0x%08x\",\"green\":\"0x%08x\","
        "\"litTextPixels\":%u,\"umdLoaded\":%s,\"warpLoaded\":%s}\n",
        pass?"true":"false",ULONG(result),step,presents,
        bgPx,redPx,greenPx,litTextPixels,umd?"true":"false",warp?"true":"false");
 return pass?0:1;
}

inline int soakTest(){
 ModuleGuard dxgiMod(L"dxgi.dll");
 ModuleGuard d3d11Mod(L"d3d11.dll");
 TestWindow w0,w1;
 UINT multiWindowPresents=0;
 UINT resizes=0;
 UINT deviceCycles=0;
 uint32_t win0Pixel=0,win1Pixel=0;
 bool umd=false,warp=false;
 const char* step="Setup";
 HRESULT result=S_OK;
 auto check=[](HRESULT hr){if(FAILED(hr))throw hr;};
 try{
  auto factoryFn=entry<decltype(&CreateDXGIFactory1)>(dxgiMod.mod,"CreateDXGIFactory1");
  auto createDev=entry<decltype(&D3D11CreateDevice)>(d3d11Mod.mod,"D3D11CreateDevice");
  if(!w0.hwnd||!w1.hwnd||!factoryFn||!createDev)throw E_FAIL;

  ComPtr<IDXGIFactory2> factory;
  check(factoryFn(IID_PPV_ARGS(factory.GetAddressOf())));
  if(!factory)throw E_FAIL;

  ComPtr<IDXGIAdapter1> adapter;
  if(!findMaliAdapter(factory.Get(),adapter.GetAddressOf())||!adapter)throw DXGI_ERROR_NOT_FOUND;

  step="MultiWindowInit";
  {
   ComPtr<ID3D11Device> dev;
   ComPtr<ID3D11DeviceContext> ctx;
   check(createDev(adapter.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                   nullptr,0,D3D11_SDK_VERSION,&dev,nullptr,&ctx));
   if(!dev||!ctx)throw E_FAIL;

   auto makeChain=[&](HWND hwnd,UINT w,UINT h,IDXGISwapChain1** out){
    DXGI_SWAP_CHAIN_DESC1 sc{};
    sc.Width=w;sc.Height=h;sc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
    sc.SampleDesc.Count=1;sc.BufferCount=2;
    sc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    check(factory->CreateSwapChainForHwnd(dev.Get(),hwnd,&sc,nullptr,nullptr,out));
   };
   ComPtr<IDXGISwapChain1> chain0,chain1;
   makeChain(w0.hwnd,320,240,chain0.GetAddressOf());
   makeChain(w1.hwnd,256,192,chain1.GetAddressOf());
   if(!chain0||!chain1)throw E_FAIL;

   struct WinRes {
    ComPtr<ID3D11Texture2D> back,staging;
    ComPtr<ID3D11RenderTargetView> rtv;
    UINT w{},h{};
   };
   auto bindTargets=[&](IDXGISwapChain1* ch,WinRes& r){
    r.rtv.Reset();r.staging.Reset();r.back.Reset();
    check(ch->GetBuffer(0,IID_PPV_ARGS(r.back.GetAddressOf())));
    if(!r.back)throw E_FAIL;
    check(dev->CreateRenderTargetView(r.back.Get(),nullptr,r.rtv.GetAddressOf()));
    if(!r.rtv)throw E_FAIL;
    D3D11_TEXTURE2D_DESC td{};
    r.back->GetDesc(&td);
    r.w=td.Width;r.h=td.Height;
    td.Usage=D3D11_USAGE_STAGING;
    td.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    td.BindFlags=0;td.MiscFlags=0;
    check(dev->CreateTexture2D(&td,nullptr,r.staging.GetAddressOf()));
    if(!r.staging)throw E_FAIL;
   };
   auto sampleCenter=[&](WinRes& r)->uint32_t{
    ctx->CopyResource(r.staging.Get(),r.back.Get());
    check(dev->GetDeviceRemovedReason());
    D3D11_MAPPED_SUBRESOURCE m{};
    check(ctx->Map(r.staging.Get(),0,D3D11_MAP_READ,0,&m));
    if(!m.pData||size_t(m.RowPitch)<size_t(r.w)*4u){ctx->Unmap(r.staging.Get(),0);throw E_FAIL;}
    const auto* row=reinterpret_cast<const uint32_t*>(
     static_cast<const uint8_t*>(m.pData)+size_t(r.h/2u)*size_t(m.RowPitch));
    const uint32_t px=row[r.w/2u];
    ctx->Unmap(r.staging.Get(),0);
    return px;
   };

   WinRes r0{},r1{};
   bindTargets(chain0.Get(),r0);
   bindTargets(chain1.Get(),r1);

   for(UINT round=0;round<16;++round){
    TestWindow::pump();
    if(round==8){
     step="MultiWindowResize";
     ctx->OMSetRenderTargets(0,nullptr,nullptr);
     r0.rtv.Reset();r0.staging.Reset();r0.back.Reset();
     r1.rtv.Reset();r1.staging.Reset();r1.back.Reset();
     ctx->Flush();
     check(chain0->ResizeBuffers(2,400,300,DXGI_FORMAT_B8G8R8A8_UNORM,0));
     check(chain1->ResizeBuffers(2,320,240,DXGI_FORMAT_B8G8R8A8_UNORM,0));
     bindTargets(chain0.Get(),r0);
     bindTargets(chain1.Get(),r1);
     resizes+=2;
    }
    step="MultiWindowRender";
    const bool odd=(round&1u)!=0;
    const float c0[4]={1.0f,0.0f,odd?1.0f:0.0f,1.0f};
    const float c1[4]={0.0f,1.0f,odd?0.0f:1.0f,1.0f};
    const uint32_t expect0=odd?0xffff00ffu:0xffff0000u;
    const uint32_t expect1=odd?0xff00ff00u:0xff00ffffu;
    ctx->OMSetRenderTargets(1,r0.rtv.GetAddressOf(),nullptr);
    ctx->ClearRenderTargetView(r0.rtv.Get(),c0);
    ctx->OMSetRenderTargets(1,r1.rtv.GetAddressOf(),nullptr);
    ctx->ClearRenderTargetView(r1.rtv.Get(),c1);
    if(round==0||round==7||round==8||round==15){
     step="MultiWindowReadback";
     win0Pixel=sampleCenter(r0);
     win1Pixel=sampleCenter(r1);
     if(win0Pixel!=expect0||win1Pixel!=expect1)throw E_FAIL;
    }
    step="MultiWindowPresent";
    check(chain0->Present(0,0));
    check(chain1->Present(0,0));
    check(dev->GetDeviceRemovedReason());
    multiWindowPresents+=2;
   }
   umd=GetModuleHandleW(L"vkbase_d3d11.dll")!=nullptr;
   warp=GetModuleHandleW(L"d3d10warp.dll")!=nullptr;
  }

  step="DeviceCycleSoak";
  for(UINT cyc=0;cyc<8;++cyc){
   ComPtr<ID3D11Device> dev;
   ComPtr<ID3D11DeviceContext> ctx;
   check(createDev(adapter.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                   nullptr,0,D3D11_SDK_VERSION,&dev,nullptr,&ctx));
   if(!dev||!ctx)throw E_FAIL;

   D3D11_TEXTURE2D_DESC td{};
   td.Width=128;td.Height=128;td.MipLevels=1;td.ArraySize=1;
   td.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
   td.SampleDesc.Count=1;
   td.Usage=D3D11_USAGE_DEFAULT;
   td.BindFlags=D3D11_BIND_RENDER_TARGET;
   ComPtr<ID3D11Texture2D> rt,stg;
   check(dev->CreateTexture2D(&td,nullptr,&rt));
   td.Usage=D3D11_USAGE_STAGING;
   td.BindFlags=0;
   td.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
   check(dev->CreateTexture2D(&td,nullptr,&stg));
   if(!rt||!stg)throw E_FAIL;

   ComPtr<ID3D11RenderTargetView> rtv;
   check(dev->CreateRenderTargetView(rt.Get(),nullptr,&rtv));
   if(!rtv)throw E_FAIL;

   const float col[4]={(cyc&1u)?1.0f:0.0f,(cyc&2u)?1.0f:0.0f,(cyc&4u)?1.0f:0.0f,1.0f};
   const uint32_t expect=0xff000000u|((cyc&1u)?0x00ff0000u:0u)|((cyc&2u)?0x0000ff00u:0u)|((cyc&4u)?0x000000ffu:0u);
   ctx->OMSetRenderTargets(1,rtv.GetAddressOf(),nullptr);
   ctx->ClearRenderTargetView(rtv.Get(),col);
   ctx->CopyResource(stg.Get(),rt.Get());

   D3D11_QUERY_DESC qd{};
   qd.Query=D3D11_QUERY_EVENT;
   ComPtr<ID3D11Query> ev;
   check(dev->CreateQuery(&qd,&ev));
   if(!ev)throw E_FAIL;
   ctx->End(ev.Get());
   ctx->Flush();
   BOOL done=FALSE;
   const ULONGLONG start=GetTickCount64();
   while(ctx->GetData(ev.Get(),&done,sizeof(done),0)==S_FALSE){
    if(GetTickCount64()-start>5000ull)throw E_FAIL;
    Sleep(1);
   }
   if(!done)throw E_FAIL;

   D3D11_MAPPED_SUBRESOURCE m{};
   check(ctx->Map(stg.Get(),0,D3D11_MAP_READ,0,&m));
   if(!m.pData||m.RowPitch<128u*4u){ctx->Unmap(stg.Get(),0);throw E_FAIL;}
   const uint32_t px=reinterpret_cast<const uint32_t*>(m.pData)[0];
   ctx->Unmap(stg.Get(),0);
   if(px!=expect)throw E_FAIL;
   check(dev->GetDeviceRemovedReason());
   if(GetModuleHandleW(L"vkbase_d3d11.dll")==nullptr)umd=false;
   if(GetModuleHandleW(L"d3d10warp.dll")!=nullptr)warp=true;
   ++deviceCycles;
  }
 }catch(const HRESULT& hr){result=hr;}
 if(result==S_OK)step="Done";
 const bool pass=result==S_OK&&multiWindowPresents==32&&resizes==2&&deviceCycles==8&&umd&&!warp;
 printf("{\"soakTest\":%s,\"hr\":\"0x%08lx\",\"step\":\"%s\","
        "\"multiWindowPresents\":%u,\"resizes\":%u,"
        "\"win0Pixel\":\"0x%08x\",\"win1Pixel\":\"0x%08x\","
        "\"deviceCycles\":%u,\"umdLoaded\":%s,\"warpLoaded\":%s}\n",
        pass?"true":"false",ULONG(result),step,
        multiWindowPresents,resizes,win0Pixel,win1Pixel,
        deviceCycles,umd?"true":"false",warp?"true":"false");
 return pass?0:1;
}

}
