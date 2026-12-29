#pragma once
#include <d3d10umddi.h>
#include <vector>
#include <type_traits>
#include "../umd11/channel.h"
namespace smoke {
inline bool test(HMODULE dll){
 auto load=[dll](const char* n){auto p=GetProcAddress(dll,n);PFND3D10DDI_OPENADAPTER f{};memcpy(&f,&p,sizeof f);return f;};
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
 struct Mock {
  bool group,queue,present,bo;
  UINT allocated,locked,polls;
  BYTE pixels[2][4096];
 };
 static Mock mck{};
 cb.pfnEscapeCb=[](HANDLE,const D3DDDICB_ESCAPE* e)->HRESULT{
  auto header=static_cast<VkbHeader*>(e->pPrivateDriverData);
  if(header->size!=e->PrivateDriverDataSize||header->major!=1)return E_INVALIDARG;
  if(header->op==VKB_ESC_CTX_INIT){
   auto p=reinterpret_cast<VkbCtxInitPkt*>(header);p->ctxId=2;p->arenaGpuVa=1ull<<32;return S_OK;
  }
  if(header->op==VKB_ESC_BO_QUERY){
   auto p=reinterpret_cast<VkbBoQueryPkt*>(header);
   if(p->hAllocation!=3)return E_FAIL;
   p->gpuVa=0x200000000ull;p->resId=42;return S_OK;
  }
  if(header->op==VKB_ESC_SHMEM_POLL){++mck.polls;return mck.queue?S_OK:E_FAIL;}
  if(header->op!=VKB_ESC_CCMD_SUBMIT)return E_INVALIDARG;
  auto p=reinterpret_cast<VkbCcmdSubmitPkt*>(header);
  wire::Cmd cmd{};memcpy(&cmd,p->reqData,sizeof cmd);
  if(cmd.len!=p->reqLen)return E_FAIL;
  switch(cmd.cmd){
  case 0:return S_OK;
  case 1:{wire::Reply r{};r.va=1ull<<32;memcpy(p->rspData,&r,sizeof r);return S_OK;}
  case 5:{
   if(mck.bo)return E_FAIL;
   wire::BoAllocRsp r{32,0,3,0,0x300000000ull,65536};memcpy(p->rspData,&r,sizeof r);mck.bo=true;return S_OK;
  }
  case 6:if(mck.group||!mck.bo)return E_FAIL;mck.bo=false;return S_OK;
  case 10:{
   if(mck.group||cmd.len!=56)return E_FAIL;
   csf::Result r{16,0,4,0};memcpy(p->rspData,&r,sizeof r);mck.group=true;return S_OK;
  }
  case 12:{
   csf::Queue q{};memcpy(&q,p->reqData,sizeof q);
   if(!mck.group||mck.queue||q.group!=4||q.bytes!=65536)return E_FAIL;
   csf::Bound b{{32,0,1,0},0x1000,0x2000};memcpy(p->rspData,&b,sizeof b);mck.queue=true;return S_OK;
  }
  case 13:if(!mck.queue)return E_FAIL;mck.queue=false;return S_OK;
  case 11:if(mck.queue||!mck.group)return E_FAIL;mck.group=false;return S_OK;
  default:return E_NOTIMPL;
  }
 };
 cb.pfnAllocateCb=[](HANDLE,D3DDDICB_ALLOCATE* p)->HRESULT{
  auto v=static_cast<const VkbAllocPriv*>(p->pAllocationInfo2->pPrivateDriverData);
  if(v->ctxId!=2||v->boSize!=4096||v->kind!=(mck.allocated==2?2u:1u))return E_FAIL;
  p->pAllocationInfo2->hAllocation=++mck.allocated;return S_OK;
 };
 cb.pfnDeallocateCb=[](HANDLE,const D3DDDICB_DEALLOCATE* p)->HRESULT{
  if(!mck.allocated||p->NumAllocations!=1||*p->HandleList!=mck.allocated)return E_FAIL;
  --mck.allocated;return S_OK;
 };
 cb.pfnLockCb=[](HANDLE,D3DDDICB_LOCK* p)->HRESULT{
  if(!p->hAllocation||p->hAllocation>2)return E_FAIL;
  p->pData=mck.pixels[p->hAllocation-1];++mck.locked;return S_OK;
 };
 cb.pfnUnlockCb=[](HANDLE,const D3DDDICB_UNLOCK*)->HRESULT{
  if(!mck.locked)return E_FAIL;
  --mck.locked;return S_OK;
 };
 DXGI_DDI_BASE_CALLBACKS callbacks{};
 callbacks.pfnPresentCb=[](HANDLE,DXGIDDICB_PRESENT* p)->HRESULT{
  mck.present=p->hSrcAllocation==3&&mck.polls>=2;return mck.present?S_OK:E_FAIL;
 };
 D3D11DDI_CORELAYER_DEVICECALLBACKS core{};
 core.pfnSetErrorCb=[](D3D10DDI_HRTCORELAYER h,HRESULT){*static_cast<bool*>(h.handle)=false;};
 for(UINT64 version:v){
  D3D10DDIARG_CALCPRIVATEDEVICESIZE size{};
  size.Interface=UINT(version>>32);
  std::vector<BYTE> mem(f.pfnCalcPrivateDeviceSize(a.hAdapter,&size));
  D3D10DDIARG_CREATEDEVICE d{};d.Interface=size.Interface;d.hDrvDevice.pDrvPrivate=mem.data();
  d.pKTCallbacks=&cb;d.p11UMCallbacks=&core;d.hRTCoreLayer.handle=&ok;
  DXGI1_2_DDI_BASE_FUNCTIONS dx{};d.DXGIBaseDDI.pDXGIDDIBaseFunctions3=&dx;
  d.DXGIBaseDDI.pDXGIBaseCallbacks=&callbacks;mck={};
  auto check=[&](auto& t){
   auto h=d.hDrvDevice;
   if(FAILED(f.pfnCreateDevice(a.hAdapter,&d)))return false;
   constexpr bool newer=std::is_same_v<std::decay_t<decltype(t)>,D3D11_1DDI_DEVICEFUNCS>;
#define SLOT(n) if(!t.pfn##n)return false;
#define SLOT11(n) if constexpr(newer){SLOT(n)}
#include "../umd11/slots.inc"
#undef SLOT
#undef SLOT11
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
   auto copy=storage,shared=storage;
   D3D10DDI_HRESOURCE dst{},scan{};dst.pDrvPrivate=copy.data();scan.pDrvPrivate=shared.data();
   t.pfnCreateResource(h,&p,dst,{});
   p.MiscFlags=D3D10_DDI_RESOURCE_MISC_SHARED;t.pfnCreateResource(h,&p,scan,{});
   D3D10DDIARG_CREATERENDERTARGETVIEW vdesc{};vdesc.hDrvResource=r;vdesc.Format=p.Format;
   std::vector<BYTE> view(t.pfnCalcPrivateRenderTargetViewSize(h,&vdesc));
   D3D10DDI_HRENDERTARGETVIEW rt{};rt.pDrvPrivate=view.data();
   t.pfnCreateRenderTargetView(h,&vdesc,rt,{});
   FLOAT red[4]={1,0,0,1};t.pfnClearRenderTargetView(h,rt,red);
   t.pfnResourceCopy(h,dst,r);
   D3D10DDI_MAPPED_SUBRESOURCE mapped{};
   t.pfnResourceMap(h,dst,0,D3D10_DDI_MAP_READ,0,&mapped);
   bool pixels=mapped.pData&&mapped.RowPitch==64&&mapped.DepthPitch==1024;
   for(UINT i=0;pixels&&i<256;i++)pixels=!memcmp(static_cast<BYTE*>(mapped.pData)+4*i,"\0\0\xff\xff",4);
   t.pfnResourceUnmap(h,dst,0);
   if constexpr(newer)t.pfnFlush(h,0);else t.pfnFlush(h);
   DXGI_DDI_ARG_PRESENT present{};present.hDevice=UINT_PTR(h.pDrvPrivate);present.hSurfaceToPresent=UINT_PTR(scan.pDrvPrivate);
   bool shown=SUCCEEDED(dx.pfnPresent(&present));
   t.pfnDestroyRenderTargetView(h,rt);
   t.pfnDestroyResource(h,scan);t.pfnDestroyResource(h,dst);t.pfnDestroyResource(h,r);t.pfnDestroyDevice(h);
   return shown&&pixels&&mck.present&&!mck.bo&&!mck.group&&!mck.queue&&!mck.allocated&&!mck.locked;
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
