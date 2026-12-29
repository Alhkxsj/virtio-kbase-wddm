#include <windows.h>
#include <d3d10umddi.h>
#include <new>
#include <utility>
#include <type_traits>
#include "../include/vkb_abi.h"
#include "layout.h"

namespace {
using H=D3D10DDI_HDEVICE;
using R=D3D10DDI_HRESOURCE;
struct Adapter { HANDLE rt; };
struct Device {
 HANDLE rt;
 const D3DDDI_DEVICECALLBACKS* cb;
 D3D10DDI_HRTCORELAYER core;
 PFND3D10DDI_SETERROR_CB error;
 PFNDDXGIDDI_PRESENTCB present;
 UINT ctx;
 UINT64 arena;
 void fail(HRESULT hr){error(core,hr);}
};
struct Resource {
 D3DKMT_HANDLE id;
 HANDLE rt;
 UINT pitch,depth;
 bool shared,mapped;
};
Device& dev(H h){return *static_cast<Device*>(h.pDrvPrivate);}
Resource& res(R h){return *static_cast<Resource*>(h.pDrvPrivate);}
bool color(DXGI_FORMAT f){
 return f==DXGI_FORMAT_B8G8R8A8_UNORM||f==DXGI_FORMAT_R8G8B8A8_UNORM;
}
void APIENTRY create(H h,const D3D11DDIARG_CREATERESOURCE* p,R r,D3D10DDI_HRTRESOURCE rt){
 auto& d=dev(h);
 auto& out=*new(r.pDrvPrivate) Resource{};
 const bool buffer=p->ResourceDimension==D3D10DDIRESOURCE_BUFFER;
 if(!p->pMipInfoList||p->pInitialDataUP||p->MipLevels!=1||p->ArraySize!=1||
    (!buffer&&(p->ResourceDimension!=D3D10DDIRESOURCE_TEXTURE2D||!color(p->Format)||
    p->SampleDesc.Count!=1||p->SampleDesc.Quality)))return d.fail(E_NOTIMPL);
 auto m=p->pMipInfoList;
 auto l=umd::layout(m->TexelWidth,buffer?1:m->TexelHeight,buffer);
 if(!l.bytes)return d.fail(E_INVALIDARG);
 const bool shared=(p->MiscFlags&D3D10_DDI_RESOURCE_MISC_SHARED)!=0;
 VkbAllocPriv v{};
 v.magic=kAllocMagic;v.ctxId=d.ctx;v.boSize=l.bytes;
 v.kind=shared?VKB_ALLOC_SHARED_DMAHEAP:VKB_ALLOC_ARENA_BO;
 v.boFlags=shared?VKB_BO_SCANOUT:VKB_BO_CPU_VISIBLE;
 v.width=m->TexelWidth;v.height=buffer?1:m->TexelHeight;v.stride=l.pitch;v.format=UINT(p->Format);
 D3DDDI_ALLOCATIONINFO2 i{};i.pPrivateDriverData=&v;i.PrivateDriverDataSize=sizeof v;
 D3DDDICB_ALLOCATE a{};a.hResource=rt.handle;a.NumAllocations=1;a.pAllocationInfo2=&i;
 HRESULT hr=d.cb->pfnAllocateCb(d.rt,&a);
 if(FAILED(hr)||!i.hAllocation)return d.fail(FAILED(hr)?hr:E_FAIL);
 out={i.hAllocation,rt.handle,l.pitch,l.pitch*v.height,shared,false};
}
void APIENTRY openResource(H h,const D3D10DDIARG_OPENRESOURCE* p,R r,D3D10DDI_HRTRESOURCE rt){
 auto& out=*new(r.pDrvPrivate) Resource{};
 if(p->NumAllocations!=1||!p->pOpenAllocationInfo2||!p->pOpenAllocationInfo2->hAllocation)
  return dev(h).fail(E_INVALIDARG);
 out={p->pOpenAllocationInfo2->hAllocation,rt.handle,0,0,true,false};
}
void APIENTRY map(H h,R r,UINT sub,D3D10_DDI_MAP mode,UINT flags,D3D10DDI_MAPPED_SUBRESOURCE* out){
 auto& d=dev(h);auto& x=res(r);*out={};
 if(!x.id||sub||x.mapped)return d.fail(E_INVALIDARG);
 if(x.shared||flags||mode==D3D10_DDI_MAP_WRITE_DISCARD||mode==D3D10_DDI_MAP_WRITE_NOOVERWRITE)
  return d.fail(E_NOTIMPL);
 D3DDDICB_LOCK l{};l.hAllocation=x.id;
 l.Flags.ReadOnly=mode==D3D10_DDI_MAP_READ;
 l.Flags.WriteOnly=mode==D3D10_DDI_MAP_WRITE;
 HRESULT hr=d.cb->pfnLockCb(d.rt,&l);
 if(FAILED(hr))return d.fail(hr);
 x.mapped=true;out->pData=l.pData;out->RowPitch=x.pitch;out->DepthPitch=x.depth;
}
void APIENTRY unmap(H h,R r,UINT sub){
 auto& d=dev(h);auto& x=res(r);
 if(sub||!x.mapped)return d.fail(E_INVALIDARG);
 D3DDDICB_UNLOCK u{};u.NumAllocations=1;u.phAllocations=&x.id;
 HRESULT hr=d.cb->pfnUnlockCb(d.rt,&u);
 if(FAILED(hr))return d.fail(hr);
 x.mapped=false;
}
void APIENTRY destroy(H h,R r){
 auto& d=dev(h);auto& x=res(r);
 if(!x.id)return;
 if(x.mapped)unmap(h,r,0);
 D3DDDICB_DEALLOCATE a{};a.hResource=x.rt;
 if(!a.hResource){a.NumAllocations=1;a.HandleList=&x.id;}
 HRESULT hr=d.cb->pfnDeallocateCb(d.rt,&a);
 if(FAILED(hr))d.fail(hr);
 x={};
}
Device& dx(DXGI_DDI_HDEVICE h){return *reinterpret_cast<Device*>(h);}
Resource& surface(DXGI_DDI_HRESOURCE r){return *reinterpret_cast<Resource*>(r);}
void dxgi(DXGI_DDI_BASE_FUNCTIONS& f){
 f.pfnPresent=[](DXGI_DDI_ARG_PRESENT* p)->HRESULT{
  auto& d=dx(p->hDevice);
  if(!d.present||!p->hSurfaceToPresent||p->SrcSubResourceIndex||p->DstSubResourceIndex)return E_NOTIMPL;
  DXGIDDICB_PRESENT a{};a.pDXGIContext=p->pDXGIContext;
  a.hSrcAllocation=surface(p->hSurfaceToPresent).id;
  if(p->hDstResource)a.hDstAllocation=surface(p->hDstResource).id;
  return d.present(d.rt,&a);
 };
 f.pfnBlt=[](DXGI_DDI_ARG_BLT*)->HRESULT{return E_NOTIMPL;};
 f.pfnGetGammaCaps=[](DXGI_DDI_ARG_GET_GAMMA_CONTROL_CAPS* p)->HRESULT{
  *p->pGammaCapabilities={};return DXGI_ERROR_UNSUPPORTED;
 };
 f.pfnRotateResourceIdentities=[](DXGI_DDI_ARG_ROTATE_RESOURCE_IDENTITIES* p)->HRESULT{
  if(!p->Resources||!p->pResources)return E_INVALIDARG;
  for(UINT i=0;i<p->Resources;i++)if(!p->pResources[i]||surface(p->pResources[i]).mapped)return E_INVALIDARG;
  for(UINT i=1;i<p->Resources;i++){
   auto& a=surface(p->pResources[i-1]);auto& b=surface(p->pResources[i]);
   std::swap(a.id,b.id);std::swap(a.rt,b.rt);
  }
  return S_OK;
 };
 f.pfnSetDisplayMode=[](DXGI_DDI_ARG_SETDISPLAYMODE* p)->HRESULT{
  auto& d=dx(p->hDevice);
  if(!d.cb->pfnSetDisplayModeCb||!p->hResource||p->SubResourceIndex)return E_INVALIDARG;
  D3DDDICB_SETDISPLAYMODE a{};a.hPrimaryAllocation=surface(p->hResource).id;
  return d.cb->pfnSetDisplayModeCb(d.rt,&a);
 };
 f.pfnSetResourcePriority=[](DXGI_DDI_ARG_SETRESOURCEPRIORITY*)->HRESULT{return E_NOTIMPL;};
 f.pfnQueryResourceResidency=[](DXGI_DDI_ARG_QUERYRESOURCERESIDENCY* p)->HRESULT{
  auto& d=dx(p->hDevice);
  if(!d.cb->pfnQueryResidencyCb)return E_NOTIMPL;
  for(SIZE_T i=0;i<p->Resources;i++){
   D3DDDI_RESIDENCYSTATUS status{};
   D3DDDICB_QUERYRESIDENCY a{};a.NumAllocations=1;a.HandleList=&surface(p->pResources[i]).id;a.pResidencyStatus=&status;
   HRESULT hr=d.cb->pfnQueryResidencyCb(d.rt,&a);
   if(FAILED(hr))return hr;
   p->pStatus[i]=static_cast<DXGI_DDI_RESIDENCY>(status);
  }
  return S_OK;
 };
}
using View=D3D10DDIARG_CREATERENDERTARGETVIEW;
template<class F> void bind(F& f){
 f={};
 f.pfnCalcPrivateResourceSize=[](H,const D3D11DDIARG_CREATERESOURCE*){return sizeof(Resource);};
 f.pfnCalcPrivateOpenedResourceSize=[](H,const D3D10DDIARG_OPENRESOURCE*){return sizeof(Resource);};
 f.pfnCreateResource=create;f.pfnOpenResource=openResource;f.pfnDestroyResource=destroy;
 f.pfnResourceMap=f.pfnStagingResourceMap=f.pfnDynamicIABufferMapNoOverwrite=
  f.pfnDynamicConstantBufferMapDiscard=f.pfnDynamicIABufferMapDiscard=f.pfnDynamicResourceMapDiscard=map;
 f.pfnResourceUnmap=f.pfnStagingResourceUnmap=f.pfnDynamicConstantBufferUnmap=
  f.pfnDynamicIABufferUnmap=f.pfnDynamicResourceUnmap=unmap;
 f.pfnCalcPrivateRenderTargetViewSize=[](H,const View*){return sizeof(View);};
 f.pfnCreateRenderTargetView=[](H h,const View* v,D3D10DDI_HRENDERTARGETVIEW t,D3D10DDI_HRTRENDERTARGETVIEW){
  if(!color(v->Format)||!v->hDrvResource.pDrvPrivate)return dev(h).fail(E_INVALIDARG);
  new(t.pDrvPrivate) View(*v);
 };
 f.pfnDestroyRenderTargetView=[](H,D3D10DDI_HRENDERTARGETVIEW t){static_cast<View*>(t.pDrvPrivate)->~View();};
 f.pfnCheckFormatSupport=[](H,DXGI_FORMAT fmt,UINT* result){
  *result=color(fmt)?D3D10_DDI_FORMAT_SUPPORT_RENDERTARGET:D3D10_DDI_FORMAT_SUPPORT_NOT_SUPPORTED;
 };
 f.pfnCheckMultisampleQualityLevels=[](H,DXGI_FORMAT fmt,UINT n,UINT* result){*result=color(fmt)&&n==1?1u:0u;};
 // Phase 3A has no deferred GPU commands. VidMm owns the context until DestroyDevice.
 if constexpr(std::is_same_v<F,D3D11DDI_DEVICEFUNCS>)f.pfnFlush=[](H){};
 else {
  f.pfnFlush=[](H,UINT)->BOOL{return FALSE;};
  f.pfnDynamicConstantBufferMapNoOverwrite=map;
 }
 f.pfnRelocateDeviceFuncs=[](H,F* table){bind(*table);};
 f.pfnDestroyDevice=[](H h){dev(h).~Device();};
}
using A=D3D10DDI_HADAPTER;
HRESULT APIENTRY makeDevice(A a,D3D10DDIARG_CREATEDEVICE* p){
 if(!p||!a.pDrvPrivate||!p->hDrvDevice.pDrvPrivate||!p->p11DeviceFuncs||
    !p->p11UMCallbacks||!p->p11UMCallbacks->pfnSetErrorCb)return E_INVALIDARG;
 const bool newer=p->Interface==D3D11_1_DDI_INTERFACE_VERSION;
 if(!newer&&p->Interface!=D3D11_0_DDI_INTERFACE_VERSION)return E_NOINTERFACE;
 auto cb=p->pKTCallbacks;
 if(!cb||!cb->pfnEscapeCb||!cb->pfnAllocateCb||!cb->pfnDeallocateCb||
    !cb->pfnLockCb||!cb->pfnUnlockCb)return E_INVALIDARG;
 VkbCtxInitPkt init{};init.h.size=sizeof init;init.h.major=1;init.h.op=VKB_ESC_CTX_INIT;
 D3DDDICB_ESCAPE e{};e.hDevice=p->hRTDevice.handle;e.pPrivateDriverData=&init;e.PrivateDriverDataSize=sizeof init;
 HRESULT hr=cb->pfnEscapeCb(static_cast<Adapter*>(a.pDrvPrivate)->rt,&e);
 if(FAILED(hr))return hr;
 if(init.ctxId<2||!init.arenaGpuVa)return E_FAIL;
 auto& b=p->DXGIBaseDDI;
 new(p->hDrvDevice.pDrvPrivate) Device{p->hRTDevice.handle,cb,p->hRTCoreLayer,
  p->p11UMCallbacks->pfnSetErrorCb,b.pDXGIBaseCallbacks?b.pDXGIBaseCallbacks->pfnPresentCb:nullptr,
  init.ctxId,init.arenaGpuVa};
 if(newer)bind(*p->p11_1DeviceFuncs);else bind(*p->p11DeviceFuncs);
 if(b.pDXGIDDIBaseFunctions)dxgi(*b.pDXGIDDIBaseFunctions);
 return S_OK;
}
HRESULT APIENTRY caps(A,const D3D10_2DDIARG_GETCAPS* p){
 if(!p||!p->pData||p->DataSize<sizeof(UINT))return E_INVALIDARG;
 switch(p->Type){
 case D3D11DDICAPS_THREADING:case D3D11DDICAPS_SHADER:
 case D3D11_1DDICAPS_D3D11_OPTIONS:case D3D11_1DDICAPS_ARCHITECTURE_INFO:
 case D3D11_1DDICAPS_SHADER_MIN_PRECISION_SUPPORT:
  ZeroMemory(p->pData,p->DataSize);return S_OK;
 case D3D11DDICAPS_3DPIPELINESUPPORT:
  // No shader pipeline advertised until 3B.
  *static_cast<UINT*>(p->pData)=0;return S_OK;
 default:return E_NOTIMPL;
 }
}
HRESULT APIENTRY versions(A,UINT* n,UINT64* v){
 if(!n)return E_INVALIDARG;
 UINT count=v?*n:0;*n=2;
 if(!v)return S_OK;
 if(count<2)return HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);
 v[0]=D3D11_1_DDI_SUPPORTED;v[1]=D3D11_0_DDI_SUPPORTED;return S_OK;
}
template<class T> HRESULT openAdapter(D3D10DDIARG_OPENADAPTER* p,T* f){
 if(!f)return E_INVALIDARG;
 auto a=new(std::nothrow) Adapter{p->hRTAdapter.handle};
 if(!a)return E_OUTOFMEMORY;
 p->hAdapter.pDrvPrivate=a;
 f->pfnCalcPrivateDeviceSize=[](A,const D3D10DDIARG_CALCPRIVATEDEVICESIZE*){return sizeof(Device);};
 f->pfnCreateDevice=makeDevice;
 f->pfnCloseAdapter=[](A h)->HRESULT{delete static_cast<Adapter*>(h.pDrvPrivate);return S_OK;};
 if constexpr(std::is_same_v<T,D3D10_2DDI_ADAPTERFUNCS>){
  f->pfnGetSupportedVersions=versions;f->pfnGetCaps=caps;
 }
 return S_OK;
}
}
extern "C" HRESULT APIENTRY OpenAdapter10_2(D3D10DDIARG_OPENADAPTER* p){
 return p?openAdapter(p,p->pAdapterFuncs_2):E_INVALIDARG;
}
extern "C" HRESULT APIENTRY OpenAdapter10(D3D10DDIARG_OPENADAPTER* p){
 return p?openAdapter(p,p->pAdapterFuncs):E_INVALIDARG;
}
static_assert(std::is_same_v<decltype(&OpenAdapter10_2),PFND3D10DDI_OPENADAPTER>);
static_assert(std::is_same_v<decltype(&OpenAdapter10),PFND3D10DDI_OPENADAPTER>);
