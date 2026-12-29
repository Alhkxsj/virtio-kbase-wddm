#pragma once
#include <d3d11.h>
#include <dxgi1_2.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cstdint>
#include <cstdio>

namespace runtime_probe {
struct ModuleGuard {
 HMODULE mod{};
 explicit ModuleGuard(LPCWSTR name):mod(LoadLibraryExW(name,nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32)){}
 ~ModuleGuard(){if(mod){const BOOL freed=FreeLibrary(mod);(void)freed;}}
 ModuleGuard(const ModuleGuard&)=delete;
 ModuleGuard& operator=(const ModuleGuard&)=delete;
};
struct StressVertex {
 float x,y,z;
 float u,v;
};
struct alignas(16) StressCB {
 float color[4];
};
static_assert(sizeof(StressCB)==16,"StressCB must be 16-byte aligned");

inline int stressTest(){
 ModuleGuard dxgiMod(L"dxgi.dll");
 ModuleGuard d3d11Mod(L"d3d11.dll");
 ModuleGuard compilerMod(L"d3dcompiler_47.dll");
 TestWindow w;
 UINT presents=0;
 UINT resizes=0;
 uint32_t lastBg=0,lastRed=0,lastMid=0;
 bool eventQueryOk=false;
 const char* step="Setup";
 ComPtr<ID3D11Device> dev;
 ComPtr<ID3D11DeviceContext> ctx;
 auto check=[](HRESULT hr){if(FAILED(hr))throw hr;};
 HRESULT result=S_OK;
 try{
  auto factoryFn=entry<decltype(&CreateDXGIFactory1)>(dxgiMod.mod,"CreateDXGIFactory1");
  auto create=entry<decltype(&D3D11CreateDevice)>(d3d11Mod.mod,"D3D11CreateDevice");
  auto compile=entry<decltype(&D3DCompile)>(compilerMod.mod,"D3DCompile");
  if(!w.hwnd||!factoryFn||!create||!compile)throw E_FAIL;
  ComPtr<IDXGIFactory2> factory;
  check(factoryFn(IID_PPV_ARGS(factory.GetAddressOf())));
  if(!factory)throw E_FAIL;
  for(UINT i=0;;++i){
   ComPtr<IDXGIAdapter1> a;
   check(factory->EnumAdapters1(i,&a));
   if(!a)throw E_FAIL;
   DXGI_ADAPTER_DESC1 desc{};
   check(a->GetDesc1(&desc));
   if(desc.VendorId!=0x1af4||(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE))continue;
   check(create(a.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                nullptr,0,D3D11_SDK_VERSION,&dev,nullptr,&ctx));
   break;
  }
  if(!dev||!ctx)throw E_FAIL;

  step="CreateSwapChain";
  DXGI_SWAP_CHAIN_DESC1 sc{};
  sc.Width=320;sc.Height=240;sc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
  sc.SampleDesc.Count=1;sc.BufferCount=2;sc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
  sc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
  ComPtr<IDXGISwapChain1> chain;
  check(factory->CreateSwapChainForHwnd(dev.Get(),w.hwnd,&sc,nullptr,nullptr,&chain));
  if(!chain)throw E_FAIL;

  step="CompileShaders";
  const char src[]=
   "cbuffer CB:register(b0){float4 uColor;}\n"
   "Texture2D gTex:register(t0);\n"
   "SamplerState gSamp:register(s0);\n"
   "struct VSIn{float3 pos:POSITION;float2 uv:TEXCOORD0;};\n"
   "struct PSIn{float4 pos:SV_Position;float2 uv:TEXCOORD0;};\n"
   "PSIn vs(VSIn i){PSIn o;o.pos=float4(i.pos,1.0);o.uv=i.uv;return o;}\n"
   "float4 ps(PSIn i):SV_Target{return gTex.Sample(gSamp,i.uv)*uColor;}\n";
  ComPtr<ID3DBlob> vbBlob,psBlob;
  check(compile(src,sizeof(src)-1,nullptr,nullptr,nullptr,"vs","vs_4_0",0,0,&vbBlob,nullptr));
  check(compile(src,sizeof(src)-1,nullptr,nullptr,nullptr,"ps","ps_4_0",0,0,&psBlob,nullptr));
  if(!vbBlob||!psBlob||!vbBlob->GetBufferPointer()||!psBlob->GetBufferPointer())throw E_FAIL;

  ComPtr<ID3D11VertexShader> vs;
  ComPtr<ID3D11PixelShader> ps;
  check(dev->CreateVertexShader(vbBlob->GetBufferPointer(),vbBlob->GetBufferSize(),nullptr,&vs));
  check(dev->CreatePixelShader(psBlob->GetBufferPointer(),psBlob->GetBufferSize(),nullptr,&ps));
  if(!vs||!ps)throw E_FAIL;

  const D3D11_INPUT_ELEMENT_DESC layoutDesc[]={
   {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
   {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,12,D3D11_INPUT_PER_VERTEX_DATA,0}
  };
  ComPtr<ID3D11InputLayout> inputLayout;
  check(dev->CreateInputLayout(layoutDesc,2,vbBlob->GetBufferPointer(),vbBlob->GetBufferSize(),&inputLayout));
  if(!inputLayout)throw E_FAIL;

  step="CreateResources";
  const StressVertex verts[6]={
   // Far opaque red triangle (z = 0.7)
   {-0.8f,-0.8f,0.7f,0.0f,1.0f},
   { 0.0f, 0.8f,0.7f,0.5f,0.0f},
   { 0.8f,-0.8f,0.7f,1.0f,1.0f},
   // Near semi-transparent green triangle (z = 0.3)
   {-0.5f,-0.5f,0.3f,0.0f,1.0f},
   { 0.0f, 0.5f,0.3f,0.5f,0.0f},
   { 0.5f,-0.5f,0.3f,1.0f,1.0f}
  };
  D3D11_BUFFER_DESC vbd{};
  vbd.ByteWidth=sizeof(verts);
  vbd.Usage=D3D11_USAGE_IMMUTABLE;
  vbd.BindFlags=D3D11_BIND_VERTEX_BUFFER;
  D3D11_SUBRESOURCE_DATA vsd{};
  vsd.pSysMem=verts;
  ComPtr<ID3D11Buffer> vbuf;
  check(dev->CreateBuffer(&vbd,&vsd,&vbuf));

  const uint16_t indices[6]={0,1,2,3,4,5};
  D3D11_BUFFER_DESC ibd{};
  ibd.ByteWidth=sizeof(indices);
  ibd.Usage=D3D11_USAGE_IMMUTABLE;
  ibd.BindFlags=D3D11_BIND_INDEX_BUFFER;
  D3D11_SUBRESOURCE_DATA isd{};
  isd.pSysMem=indices;
  ComPtr<ID3D11Buffer> ibuf;
  check(dev->CreateBuffer(&ibd,&isd,&ibuf));

  D3D11_BUFFER_DESC cbd{};
  cbd.ByteWidth=sizeof(StressCB);
  cbd.Usage=D3D11_USAGE_DEFAULT;
  cbd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
  ComPtr<ID3D11Buffer> cbuf;
  check(dev->CreateBuffer(&cbd,nullptr,&cbuf));

  uint32_t texels[16];
  for(auto& px:texels)px=0xffffffffu;
  D3D11_TEXTURE2D_DESC srvTexDesc{};
  srvTexDesc.Width=4;srvTexDesc.Height=4;srvTexDesc.MipLevels=1;srvTexDesc.ArraySize=1;
  srvTexDesc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;srvTexDesc.SampleDesc.Count=1;
  srvTexDesc.Usage=D3D11_USAGE_IMMUTABLE;srvTexDesc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
  D3D11_SUBRESOURCE_DATA tsd{};
  tsd.pSysMem=texels;tsd.SysMemPitch=4u*sizeof(uint32_t);
  ComPtr<ID3D11Texture2D> srvTex;
  check(dev->CreateTexture2D(&srvTexDesc,&tsd,&srvTex));
  if(!srvTex)throw E_FAIL;
  ComPtr<ID3D11ShaderResourceView> srv;
  check(dev->CreateShaderResourceView(srvTex.Get(),nullptr,&srv));
  if(!srv)throw E_FAIL;

  D3D11_SAMPLER_DESC sampDesc{};
  sampDesc.Filter=D3D11_FILTER_MIN_MAG_MIP_POINT;
  sampDesc.AddressU=D3D11_TEXTURE_ADDRESS_CLAMP;
  sampDesc.AddressV=D3D11_TEXTURE_ADDRESS_CLAMP;
  sampDesc.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
  sampDesc.MaxAnisotropy=1;
  sampDesc.ComparisonFunc=D3D11_COMPARISON_NEVER;
  sampDesc.MaxLOD=D3D11_FLOAT32_MAX;
  ComPtr<ID3D11SamplerState> sampler;
  check(dev->CreateSamplerState(&sampDesc,&sampler));

  D3D11_DEPTH_STENCIL_DESC dsDesc{};
  dsDesc.DepthEnable=TRUE;
  dsDesc.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;
  dsDesc.DepthFunc=D3D11_COMPARISON_LESS;
  ComPtr<ID3D11DepthStencilState> dsState;
  check(dev->CreateDepthStencilState(&dsDesc,&dsState));

  D3D11_BLEND_DESC blendDesc{};
  blendDesc.RenderTarget[0].BlendEnable=TRUE;
  blendDesc.RenderTarget[0].SrcBlend=D3D11_BLEND_SRC_ALPHA;
  blendDesc.RenderTarget[0].DestBlend=D3D11_BLEND_INV_SRC_ALPHA;
  blendDesc.RenderTarget[0].BlendOp=D3D11_BLEND_OP_ADD;
  blendDesc.RenderTarget[0].SrcBlendAlpha=D3D11_BLEND_ONE;
  blendDesc.RenderTarget[0].DestBlendAlpha=D3D11_BLEND_INV_SRC_ALPHA;
  blendDesc.RenderTarget[0].BlendOpAlpha=D3D11_BLEND_OP_ADD;
  blendDesc.RenderTarget[0].RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
  ComPtr<ID3D11BlendState> blendState;
  check(dev->CreateBlendState(&blendDesc,&blendState));

  D3D11_QUERY_DESC qd{};
  qd.Query=D3D11_QUERY_EVENT;
  ComPtr<ID3D11Query> eventQuery;
  check(dev->CreateQuery(&qd,&eventQuery));
  if(!vbuf||!ibuf||!cbuf||!sampler||!dsState||!blendState||!eventQuery)throw E_FAIL;

  ComPtr<ID3D11Texture2D> back,depthTex,read;
  ComPtr<ID3D11RenderTargetView> view;
  ComPtr<ID3D11DepthStencilView> dsv;
  auto bindTargets=[&](UINT width,UINT height){
   step="BindTargets";
   check(chain->GetBuffer(0,IID_PPV_ARGS(back.GetAddressOf())));
   if(!back)throw E_FAIL;
   check(dev->CreateRenderTargetView(back.Get(),nullptr,&view));
   D3D11_TEXTURE2D_DESC dd{};
   dd.Width=width;dd.Height=height;dd.MipLevels=1;dd.ArraySize=1;
   dd.Format=DXGI_FORMAT_D24_UNORM_S8_UINT;dd.SampleDesc.Count=1;
   dd.Usage=D3D11_USAGE_DEFAULT;dd.BindFlags=D3D11_BIND_DEPTH_STENCIL;
   check(dev->CreateTexture2D(&dd,nullptr,&depthTex));
   if(!depthTex)throw E_FAIL;
   check(dev->CreateDepthStencilView(depthTex.Get(),nullptr,&dsv));
   D3D11_TEXTURE2D_DESC rd{};
   back->GetDesc(&rd);
   if(rd.Width!=width||rd.Height!=height)throw E_FAIL;
   rd.Usage=D3D11_USAGE_STAGING;rd.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
   rd.BindFlags=rd.MiscFlags=0;
   check(dev->CreateTexture2D(&rd,nullptr,&read));
   if(!view||!dsv||!read)throw E_FAIL;
   D3D11_VIEWPORT vp{0.0f,0.0f,static_cast<float>(width),static_cast<float>(height),0.0f,1.0f};
   ctx->RSSetViewports(1,&vp);
  };
  auto runFrames=[&](UINT width,UINT height,UINT count){
   const UINT stride=sizeof(StressVertex),offset=0;
   const float blendFactor[4]={0.0f,0.0f,0.0f,0.0f};
   const float blue[4]={0.0f,0.0f,1.0f,1.0f};
   const StressCB redCb{{1.0f,0.0f,0.0f,1.0f}};
   const StressCB greenCb{{0.0f,1.0f,0.0f,0.5f}};
   for(UINT f=0;f<count;++f){
    TestWindow::pump();
    step="Clear";
    ctx->OMSetRenderTargets(1,view.GetAddressOf(),dsv.Get());
    ctx->OMSetDepthStencilState(dsState.Get(),0);
    ctx->OMSetBlendState(blendState.Get(),blendFactor,0xffffffffu);
    ctx->ClearRenderTargetView(view.Get(),blue);
    ctx->ClearDepthStencilView(dsv.Get(),D3D11_CLEAR_DEPTH|D3D11_CLEAR_STENCIL,1.0f,0);

    step="Draw";
    ctx->IASetInputLayout(inputLayout.Get());
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->IASetVertexBuffers(0,1,vbuf.GetAddressOf(),&stride,&offset);
    ctx->IASetIndexBuffer(ibuf.Get(),DXGI_FORMAT_R16_UINT,0);
    ctx->VSSetShader(vs.Get(),nullptr,0);
    ctx->PSSetShader(ps.Get(),nullptr,0);
    ctx->PSSetConstantBuffers(0,1,cbuf.GetAddressOf());
    ctx->PSSetShaderResources(0,1,srv.GetAddressOf());
    ctx->PSSetSamplers(0,1,sampler.GetAddressOf());

    ctx->UpdateSubresource(cbuf.Get(),0,nullptr,&redCb,0,0);
    ctx->DrawIndexed(3,0,0);
    ctx->UpdateSubresource(cbuf.Get(),0,nullptr,&greenCb,0,0);
    ctx->DrawIndexed(3,3,0);
    check(dev->GetDeviceRemovedReason());

    step="EventQuery";
    ctx->End(eventQuery.Get());
    ctx->Flush();
    BOOL done=FALSE;
    const ULONGLONG deadline=GetTickCount64()+5000ULL;
    for(;;){
     const HRESULT qhr=ctx->GetData(eventQuery.Get(),&done,sizeof(done),0);
     if(qhr==S_OK&&done){eventQueryOk=true;break;}
     if(FAILED(qhr))throw qhr;
     if(GetTickCount64()>=deadline)throw E_FAIL;
     Sleep(1);
    }

    step="CopyResource";
    ctx->CopyResource(read.Get(),back.Get());
    check(dev->GetDeviceRemovedReason());

    step="Map";
    D3D11_MAPPED_SUBRESOURCE m{};
    check(ctx->Map(read.Get(),0,D3D11_MAP_READ,0,&m));
    if(!m.pData||m.RowPitch<size_t(width)*4u){ctx->Unmap(read.Get(),0);throw E_FAIL;}

    step="Readback";
    auto pixel=[&](UINT x,UINT y){
     return reinterpret_cast<const uint32_t*>(static_cast<const BYTE*>(m.pData)+size_t(y)*m.RowPitch)[x];
    };
    const uint32_t bgPx=pixel(2,2);
    const uint32_t redPx=pixel(width/2,(height*825u)/1000u);
    const uint32_t midPx=pixel(width/2,height/2);
    lastBg=bgPx;lastRed=redPx;lastMid=midPx;
    ctx->Unmap(read.Get(),0);

    auto chB=[](uint32_t px){return px&0xffu;};
    auto chG=[](uint32_t px){return (px>>8)&0xffu;};
    auto chR=[](uint32_t px){return (px>>16)&0xffu;};
    const bool bgOk=chB(bgPx)>=245u&&chG(bgPx)<=8u&&chR(bgPx)<=8u;
    const bool redOk=chR(redPx)>=245u&&chG(redPx)<=8u&&chB(redPx)<=8u;
    const bool midOk=chR(midPx)>=112u&&chR(midPx)<=144u&&chG(midPx)>=112u&&chG(midPx)<=144u&&chB(midPx)<=8u;
    if(!bgOk||!redOk||!midOk)throw E_FAIL;

    step="Present";
    check(chain->Present(0,0));
    check(dev->GetDeviceRemovedReason());
    ++presents;
   }
  };
  auto resizeTo=[&](UINT width,UINT height){
   step="ResizeBuffers";
   ctx->OMSetRenderTargets(0,nullptr,nullptr);
   ctx->Flush();
   view.Reset();
   back.Reset();
   dsv.Reset();
   depthTex.Reset();
   read.Reset();
   check(chain->ResizeBuffers(2,width,height,DXGI_FORMAT_B8G8R8A8_UNORM,0));
   ++resizes;
   bindTargets(width,height);
  };

  bindTargets(320,240);
  runFrames(320,240,3);
  resizeTo(480,360);
  runFrames(480,360,3);
  resizeTo(320,240);
  runFrames(320,240,2);
 }catch(const HRESULT& hr){result=hr;}
 if(result==S_OK)step="Done";
 const bool umd=GetModuleHandleW(L"vkbase_d3d11.dll")!=nullptr;
 const bool warp=GetModuleHandleW(L"d3d10warp.dll")!=nullptr;
 printf("{\"result\":\"0x%08lx\",\"step\":\"%s\",\"presents\":%u,\"resizes\":%u,"
        "\"bg\":\"0x%08x\",\"red\":\"0x%08x\",\"mid\":\"0x%08x\","
        "\"eventQueryOk\":%s,\"umdLoaded\":%s,\"warpLoaded\":%s}\n",
        ULONG(result),step,presents,resizes,lastBg,lastRed,lastMid,
        eventQueryOk?"true":"false",umd?"true":"false",warp?"true":"false");
 return result==S_OK&&presents==8&&resizes==2&&eventQueryOk&&umd&&!warp?0:1;
}
}
