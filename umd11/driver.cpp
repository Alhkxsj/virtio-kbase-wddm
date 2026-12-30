#include <windows.h>
#include <d3d10umddi.h>
#include <new>
#include <utility>
#include <type_traits>
#include "../include/vkb_abi.h"
#include "layout.h"
#include "../include/surface.h"
#include "channel.h"
#include <algorithm>

namespace {
using H=D3D10DDI_HDEVICE;
using R=D3D10DDI_HRESOURCE;
#include "state.h"
struct Adapter { HANDLE rt; };
struct Device {
 HANDLE rt;
 const D3DDDI_DEVICECALLBACKS* cb;
 D3D10DDI_HRTCORELAYER core;
 PFND3D10DDI_SETERROR_CB error;
 PFNDDXGIDDI_PRESENTCB present;
 HANDLE wddmCtx;
 UINT ctx;
 UINT64 arena;
 csf::Channel channel;
 Pipeline state;
 void fail(HRESULT hr){error(core,hr);}
};
struct Resource {
 D3DKMT_HANDLE id;
 HANDLE rt;
 UINT pitch,depth;
 bool shared,mapped;
 UINT width,height,unit;DXGI_FORMAT format;D3D10_DDI_BOX dirty;
 UINT resId;bool primary;
};
Device& dev(H h){return *static_cast<Device*>(h.pDrvPrivate);}
Resource& res(R h){return *static_cast<Resource*>(h.pDrvPrivate);}
bool color(DXGI_FORMAT f){
 return f==DXGI_FORMAT_B8G8R8A8_UNORM||f==DXGI_FORMAT_B8G8R8X8_UNORM||f==DXGI_FORMAT_R8G8B8A8_UNORM;
}
static_assert(DXGI_FORMAT_B8G8R8A8_UNORM==vkb::bgra8&&DXGI_FORMAT_R8G8B8A8_UNORM==vkb::rgba8&&
              DXGI_FORMAT_B8G8R8X8_UNORM==vkb::bgrx8);
bool querySurface(Device& d,D3DKMT_HANDLE id,VkbSurfacePkt& q){
 q.hAllocation=id;
 return id&&d.channel.call(VKB_ESC_SURFACE_QUERY,q)&&q.hAllocation==id&&vkb::valid(q);
}
void update(H,R,UINT,const D3D10_DDI_BOX*,const void*,UINT,UINT,UINT);
void APIENTRY create(H h,const D3D11DDIARG_CREATERESOURCE* p,R r,D3D10DDI_HRTRESOURCE rt){
 auto& d=dev(h);
 if(!p||!r.pDrvPrivate)return dev(h).fail(E_INVALIDARG);
 new(r.pDrvPrivate) Resource{};
 auto& out=res(r);
 const bool buffer=p->ResourceDimension==D3D10DDIRESOURCE_BUFFER;
 if(!p->pMipInfoList||p->MipLevels!=1||p->ArraySize!=1||
    (!buffer&&(p->ResourceDimension!=D3D10DDIRESOURCE_TEXTURE2D||!color(p->Format)||
    p->SampleDesc.Count!=1||p->SampleDesc.Quality)))return d.fail(E_NOTIMPL);
 auto m=p->pMipInfoList;
 auto l=umd::layout(m->TexelWidth,buffer?1:m->TexelHeight,buffer);
 if(!l.bytes||m->TexelWidth>INT_MAX||m->TexelHeight>INT_MAX)return d.fail(E_INVALIDARG);
 const bool present=(p->BindFlags&D3D10_DDI_BIND_PRESENT)!=0;
 const bool shared=present||(p->MiscFlags&D3D10_DDI_RESOURCE_MISC_SHARED)!=0;
 if(p->pPrimaryDesc&&(!present||p->pPrimaryDesc->VidPnSourceId))return d.fail(E_INVALIDARG);
 if(shared&&(buffer||p->pInitialDataUP||p->MapFlags))return d.fail(E_NOTIMPL);
 VkbAllocPriv v{};
 v.magic=kAllocMagic;v.ctxId=d.ctx;v.boSize=l.bytes;
 v.kind=shared?VKB_ALLOC_SHARED_DMAHEAP:VKB_ALLOC_ARENA_BO;
 v.boFlags=shared?VKB_BO_SCANOUT:VKB_BO_CPU_VISIBLE;
 v.width=m->TexelWidth;v.height=buffer?1:m->TexelHeight;v.stride=l.pitch;v.format=UINT(p->Format);
 v.primary=p->pPrimaryDesc?1u:0u;
 if(shared&&!vkb::valid(v))return d.fail(E_INVALIDARG);
 D3DDDI_ALLOCATIONINFO2 i{};i.pPrivateDriverData=&v;i.PrivateDriverDataSize=sizeof v;
 if(p->pPrimaryDesc){i.Flags.Primary=1;i.VidPnSourceId=p->pPrimaryDesc->VidPnSourceId;}
 D3DDDICB_ALLOCATE a{};a.hResource=rt.handle;a.NumAllocations=1;a.pAllocationInfo2=&i;
 HRESULT hr=d.cb->pfnAllocateCb(d.rt,&a);
 if(FAILED(hr)||!i.hAllocation)return d.fail(FAILED(hr)?hr:E_FAIL);
 out={i.hAllocation,rt.handle,l.pitch,l.pitch*v.height,shared,false,v.width,v.height,buffer?1u:4u,p->Format,{}};
 out.primary=v.primary!=0;
 if(p->pInitialDataUP)update(h,r,0,nullptr,p->pInitialDataUP->pSysMem,p->pInitialDataUP->SysMemPitch,0,0);
}
void APIENTRY openResource(H h,const D3D10DDIARG_OPENRESOURCE* p,R r,D3D10DDI_HRTRESOURCE rt){
 if(!p||!r.pDrvPrivate)return dev(h).fail(E_INVALIDARG);
 new(r.pDrvPrivate) Resource{};
 auto& out=res(r);
 if(p->NumAllocations!=1||!p->pOpenAllocationInfo2||!p->pOpenAllocationInfo2->hAllocation)
  return dev(h).fail(E_INVALIDARG);
 const auto id=p->pOpenAllocationInfo2->hAllocation;
 VkbSurfacePkt q{};
 if(!querySurface(dev(h),id,q))return dev(h).fail(DXGI_ERROR_INVALID_CALL);
 out={id,rt.handle,q.stride,q.stride*q.height,true,false,q.width,q.height,4,
      DXGI_FORMAT(q.dxgiFormat),{},q.resId,q.primary!=0};
}
void APIENTRY map(H h,R r,UINT sub,D3D10_DDI_MAP mode,UINT flags,D3D10DDI_MAPPED_SUBRESOURCE* out){
 auto& d=dev(h);
 if(!out)return d.fail(E_INVALIDARG);
 *out={};
 if(!r.pDrvPrivate)return d.fail(E_INVALIDARG);
 auto& x=res(r);
 if(mode!=D3D10_DDI_MAP_READ&&mode!=D3D10_DDI_MAP_WRITE&&mode!=D3D10_DDI_MAP_READWRITE&&
    mode!=D3D10_DDI_MAP_WRITE_DISCARD&&mode!=D3D10_DDI_MAP_WRITE_NOOVERWRITE)return d.fail(E_INVALIDARG);
 if(!x.id||sub||x.mapped)return d.fail(E_INVALIDARG);
 if(x.shared||flags)
  return d.fail(E_NOTIMPL);
 D3DDDICB_LOCK l{};l.hAllocation=x.id;
 l.Flags.ReadOnly=mode==D3D10_DDI_MAP_READ;
 l.Flags.WriteOnly=mode!=D3D10_DDI_MAP_READ&&mode!=D3D10_DDI_MAP_READWRITE;
 HRESULT hr=d.cb->pfnLockCb(d.rt,&l);
 if(FAILED(hr))return d.fail(hr);
 x.mapped=true;
 if(!l.pData){D3DDDICB_UNLOCK u{};u.NumAllocations=1;u.phAllocations=&x.id;
  const HRESULT unlocked=d.cb->pfnUnlockCb(d.rt,&u);
  x.mapped=FAILED(unlocked);
  return d.fail(x.mapped?unlocked:E_FAIL);}
 if(mode!=D3D10_DDI_MAP_READ)x.dirty={0,0,0,LONG(x.width),LONG(x.height),1};
 out->pData=l.pData;out->RowPitch=x.pitch;out->DepthPitch=x.depth;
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
 if(x.mapped){unmap(h,r,0);if(x.mapped)return;}
 D3DDDICB_DEALLOCATE a{};a.hResource=x.rt;
 if(!a.hResource){a.NumAllocations=1;a.HandleList=&x.id;}
 HRESULT hr=d.cb->pfnDeallocateCb(d.rt,&a);
 if(FAILED(hr))return d.fail(hr);
 x={};
}
#include "present.h"
#include "bindings.h"
using View=D3D10DDIARG_CREATERENDERTARGETVIEW;
#include "arena.h"
template<class F> void bind(F& f){
 f={};state(f);
 f.pfnClearRenderTargetView=clear;
 f.pfnResourceCopy=[](H h,R a,R b){
  if(res(a).width!=res(b).width||res(a).height!=res(b).height)return dev(h).fail(E_INVALIDARG);
  region(h,a,0,0,0,0,b,0,nullptr);
 };
 f.pfnResourceCopyRegion=[](H h,auto... args){region(h,args...);};
 f.pfnDefaultConstantBufferUpdateSubresourceUP=f.pfnResourceUpdateSubresourceUP=[](H h,auto... args){update(h,args...);};
 f.pfnResourceIsStagingBusy=[](H,R r)->BOOL{return res(r).mapped;};
 f.pfnCheckCounterInfo=[](H,auto* info){*info={};};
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
  *result=color(fmt)?(D3D10_DDI_FORMAT_SUPPORT_RENDERTARGET|D3D10_DDI_FORMAT_SUPPORT_BLENDABLE):D3D10_DDI_FORMAT_SUPPORT_NOT_SUPPORTED;
 };
 f.pfnCheckMultisampleQualityLevels=[](H,DXGI_FORMAT fmt,UINT n,UINT* result){*result=color(fmt)&&n==1?1u:0u;};
 // Phase 3A has no deferred GPU commands. VidMm owns the context until DestroyDevice.
 if constexpr(std::is_same_v<F,D3D11DDI_DEVICEFUNCS>)f.pfnFlush=[](H h){if(!dev(h).channel.flush())dev(h).fail(E_FAIL);};
 else {
  f.pfnFlush=[](H h,UINT)->BOOL{if(!dev(h).channel.flush())dev(h).fail(E_FAIL);return FALSE;};
  f.pfnDynamicConstantBufferMapNoOverwrite=map;
  f.pfnCheckDirectFlipSupport=[](H h,R r1,R r2,UINT flags,BOOL* supported){
   if(!supported)return;
   *supported=FALSE;
   if((flags&~1u)||!r1.pDrvPrivate||!r2.pDrvPrivate)return;
   auto& a=res(r1);auto& b=res(r2);
   if(a.width!=b.width||a.height!=b.height||a.format!=b.format||a.pitch!=b.pitch)return;
   *supported=(ready(dev(h),a)&&ready(dev(h),b))?TRUE:FALSE;
  };
  f.pfnClearView=[](H h,D3D11DDI_HANDLETYPE type,VOID* view,const FLOAT color[4],const D3D10_DDI_RECT* rects,UINT count){
   if(type!=D3D10DDI_HT_RENDERTARGETVIEW||!view){dev(h).fail(E_NOTIMPL);return;}
   clearRects(h,D3D10DDI_HRENDERTARGETVIEW{view},color,rects,count);
  };
  f.pfnDiscard=[](H h,D3D11DDI_HANDLETYPE type,VOID* obj,const D3D10_DDI_RECT*,UINT){
   if(!obj){dev(h).fail(E_INVALIDARG);return;}
   if(type==D3D10DDI_HT_RESOURCE)static_cast<Resource*>(obj)->dirty={};
   else if(type==D3D10DDI_HT_RENDERTARGETVIEW){
    auto* v=static_cast<View*>(obj);
    if(v->hDrvResource.pDrvPrivate)res(v->hDrvResource).dirty={};
   }
  };
 }
 f.pfnRelocateDeviceFuncs=[](H,F* table){bind(*table);};
 f.pfnDestroyDevice=[](H h){
  auto& d=dev(h);
  if(!d.channel.stop())d.fail(E_FAIL);
  if(d.wddmCtx&&d.cb->pfnDestroyContextCb){
   D3DDDICB_DESTROYCONTEXT dc{d.wddmCtx};
   d.cb->pfnDestroyContextCb(d.rt,&dc);
   d.wddmCtx=nullptr;
  }
  d.~Device();
 };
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
 HANDLE wddmCtx=nullptr;
 if(cb->pfnCreateContextCb){
  D3DDDICB_CREATECONTEXT cc{};cc.NodeOrdinal=0;cc.EngineAffinity=1;
  hr=cb->pfnCreateContextCb(p->hRTDevice.handle,&cc);
  if(FAILED(hr)||!cc.hContext)return FAILED(hr)?hr:E_FAIL;
  wddmCtx=cc.hContext;
 }
 csf::Channel channel{static_cast<Adapter*>(a.pDrvPrivate)->rt,p->hRTDevice.handle,cb->pfnEscapeCb};
 if(!channel.start(init.arenaGpuVa)){
  channel.stop();
  if(wddmCtx&&cb->pfnDestroyContextCb){D3DDDICB_DESTROYCONTEXT dc{wddmCtx};cb->pfnDestroyContextCb(p->hRTDevice.handle,&dc);}
  return E_FAIL;
 }
 new(p->hDrvDevice.pDrvPrivate) Device{p->hRTDevice.handle,cb,p->hRTCoreLayer,
  p->p11UMCallbacks->pfnSetErrorCb,b.pDXGIBaseCallbacks?b.pDXGIBaseCallbacks->pfnPresentCb:nullptr,
  wddmCtx,init.ctxId,init.arenaGpuVa,channel,{}};
 if(newer)bind(*p->p11_1DeviceFuncs);else bind(*p->p11DeviceFuncs);
 if(b.pDXGIDDIBaseFunctions){if(newer)dxgi(*b.pDXGIDDIBaseFunctions3);else dxgi(*b.pDXGIDDIBaseFunctions);}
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
 if(!p||!f)return E_INVALIDARG;
 auto a=new(std::nothrow) Adapter;
 if(!a)return E_OUTOFMEMORY;
 a->rt=p->hRTAdapter.handle;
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
