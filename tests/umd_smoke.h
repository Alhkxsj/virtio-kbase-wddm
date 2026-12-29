#pragma once
#include <d3d10umddi.h>
#include <vector>
namespace smoke {
inline bool test(HMODULE dll){
 auto load=[dll](const char* n){return reinterpret_cast<PFND3D10DDI_OPENADAPTER>(GetProcAddress(dll,n));};
 auto legacy=load("OpenAdapter10"),open=load("OpenAdapter10_2");
 if(!legacy||!open)return false;
 D3D10DDIARG_OPENADAPTER a{};
 D3D10DDI_ADAPTERFUNCS old{};a.pAdapterFuncs=&old;
 if(FAILED(legacy(&a))||!old.pfnCloseAdapter||FAILED(old.pfnCloseAdapter(a.hAdapter)))return false;
 D3D10_2DDI_ADAPTERFUNCS f{};a.pAdapterFuncs_2=&f;
 if(FAILED(open(&a))||!f.pfnCloseAdapter||!f.pfnCreateDevice||!f.pfnCalcPrivateDeviceSize||
    !f.pfnGetSupportedVersions||!f.pfnGetCaps)return false;
 UINT count=0;UINT64 v[2]{};
 bool ok=SUCCEEDED(f.pfnGetSupportedVersions(a.hAdapter,&count,nullptr))&&count==2&&
  SUCCEEDED(f.pfnGetSupportedVersions(a.hAdapter,&count,v))&&
  v[0]==D3D11_1_DDI_SUPPORTED&&v[1]==D3D11_0_DDI_SUPPORTED;
 D3D11DDI_THREADING_CAPS caps{};
 D3D10_2DDIARG_GETCAPS c{D3D11DDICAPS_THREADING,nullptr,&caps,sizeof caps};
 ok=ok&&SUCCEEDED(f.pfnGetCaps(a.hAdapter,&c))&&!caps.Caps;
 D3DDDI_DEVICECALLBACKS cb{};
 cb.pfnEscapeCb=[](HANDLE,const D3DDDICB_ESCAPE* e)->HRESULT{
  if(e->PrivateDriverDataSize!=sizeof(VkbCtxInitPkt))return E_INVALIDARG;
  auto p=static_cast<VkbCtxInitPkt*>(e->pPrivateDriverData);
  if(p->h.op!=VKB_ESC_CTX_INIT)return E_INVALIDARG;
  p->ctxId=2;p->arenaGpuVa=1ull<<32;return S_OK;
 };
 cb.pfnAllocateCb=[](HANDLE,D3DDDICB_ALLOCATE* p)->HRESULT{p->pAllocationInfo2->hAllocation=7;return S_OK;};
 cb.pfnDeallocateCb=[](HANDLE,const D3DDDICB_DEALLOCATE*)->HRESULT{return S_OK;};
 cb.pfnLockCb=[](HANDLE,D3DDDICB_LOCK* p)->HRESULT{static BYTE bytes[4096];p->pData=bytes;return S_OK;};
 cb.pfnUnlockCb=[](HANDLE,const D3DDDICB_UNLOCK*)->HRESULT{return S_OK;};
 D3D11DDI_CORELAYER_DEVICECALLBACKS core{};
 core.pfnSetErrorCb=[](D3D10DDI_HRTCORELAYER h,HRESULT){*static_cast<bool*>(h.handle)=false;};
 for(UINT64 version:v){
  D3D10DDIARG_CALCPRIVATEDEVICESIZE size{};
  size.Interface=UINT(version>>32);
  std::vector<BYTE> mem(f.pfnCalcPrivateDeviceSize(a.hAdapter,&size));
  D3D10DDIARG_CREATEDEVICE d{};d.Interface=size.Interface;d.hDrvDevice.pDrvPrivate=mem.data();
  d.pKTCallbacks=&cb;d.p11UMCallbacks=&core;d.hRTCoreLayer.handle=&ok;
  DXGI_DDI_BASE_FUNCTIONS dx{};d.DXGIBaseDDI.pDXGIDDIBaseFunctions=&dx;
  auto check=[&](auto& t){
   auto h=d.hDrvDevice;
   if(FAILED(f.pfnCreateDevice(a.hAdapter,&d)))return false;
   if(!t.pfnDestroyDevice||!t.pfnFlush||!t.pfnCreateResource||!t.pfnCalcPrivateResourceSize||
      !t.pfnResourceMap||!t.pfnResourceUnmap||!t.pfnDestroyResource||!t.pfnOpenResource||
      !t.pfnCalcPrivateOpenedResourceSize||!t.pfnCreateRenderTargetView||!t.pfnDestroyRenderTargetView||
      !t.pfnCheckFormatSupport||!t.pfnCheckMultisampleQualityLevels||!dx.pfnPresent||!dx.pfnBlt||
      !dx.pfnGetGammaCaps||!dx.pfnSetDisplayMode||!dx.pfnRotateResourceIdentities||!dx.pfnQueryResourceResidency)return false;
   D3D10DDI_MIPINFO m{16,16,1,16,16,1};
   D3D11DDIARG_CREATERESOURCE p{};p.pMipInfoList=&m;p.ArraySize=p.MipLevels=p.SampleDesc.Count=1;
   p.ResourceDimension=D3D10DDIRESOURCE_TEXTURE2D;p.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
   std::vector<BYTE> storage(t.pfnCalcPrivateResourceSize(h,&p));
   D3D10DDI_HRESOURCE r{};r.pDrvPrivate=storage.data();
   t.pfnCreateResource(h,&p,r,{});
   D3D10DDI_MAPPED_SUBRESOURCE mapped{};
   t.pfnResourceMap(h,r,0,D3D10_DDI_MAP_WRITE,0,&mapped);
   t.pfnResourceUnmap(h,r,0);t.pfnDestroyResource(h,r);t.pfnDestroyDevice(h);
   return mapped.pData&&mapped.RowPitch==64&&mapped.DepthPitch==1024;
  };
  if(d.Interface==D3D11_1_DDI_INTERFACE_VERSION){
   D3D11_1DDI_DEVICEFUNCS t{};d.p11_1DeviceFuncs=&t;if(!check(t))ok=false;
  }else{
   D3D11DDI_DEVICEFUNCS t{};d.p11DeviceFuncs=&t;if(!check(t))ok=false;
  }
 }
 return SUCCEEDED(f.pfnCloseAdapter(a.hAdapter))&&ok;
}
inline int run(){
 auto dll=LoadLibraryExW(L"vkbase_umd11.dll",nullptr,LOAD_LIBRARY_SEARCH_APPLICATION_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
 bool ok=dll&&test(dll);
 if(dll)FreeLibrary(dll);
 printf("{\"umd11\":%s,\"callbacks\":\"mock\"}\\n",ok?"true":"false");
 return ok?0:7;
}
}
