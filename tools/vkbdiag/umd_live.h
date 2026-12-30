#pragma once
#include <windows.h>
#include <winternl.h>
#include <d3dkmthk.h>
#include <d3d10umddi.h>
#include <cstdio>
#include <cstring>
#include <vector>
#include "../../include/vkb_abi.h"

namespace umd_live {

struct Track {
 HANDLE rt{};
 D3DKMT_HANDLE res{};
 D3DKMT_HANDLE alloc{};
 bool arena{};
};

struct State {
 D3DKMT_HANDLE adapter{};
 D3DKMT_HANDLE device{};
 D3DKMT_HANDLE pagingQueue{};
 D3DKMT_HANDLE pagingSync{};
 D3DKMT_HANDLE kmtCtx{};
 HANDLE wddmCtx{};
 std::vector<Track> tracks;
 UINT presents{};
 D3DKMT_HANDLE lastSrc{};
 D3DKMT_HANDLE lastDst{};
 UINT lastSrcRes{};
 UINT lastDstRes{};
 HRESULT error{S_OK};
};

inline State* g_live = nullptr;

inline HRESULT NtToHr(NTSTATUS s){
 return s>=0?S_OK:HRESULT_FROM_NT(s);
}

inline HRESULT APIENTRY LiveEscape(HANDLE,const D3DDDICB_ESCAPE* e){
 auto* st=g_live;
 if(!st||!e)return E_INVALIDARG;
 D3DKMT_ESCAPE k{};
 k.hAdapter=st->adapter;
 k.hDevice=st->device;
 k.Type=D3DKMT_ESCAPE_DRIVERPRIVATE;
 k.pPrivateDriverData=e->pPrivateDriverData;
 k.PrivateDriverDataSize=e->PrivateDriverDataSize;
 return NtToHr(D3DKMTEscape(&k));
}

inline HRESULT APIENTRY LiveAllocate(HANDLE,D3DDDICB_ALLOCATE* p){
 auto* st=g_live;
 if(!st||!p||p->NumAllocations!=1||!p->pAllocationInfo2)return E_INVALIDARG;
 auto& info=p->pAllocationInfo2[0];
 auto* priv=static_cast<const VkbAllocPriv*>(info.pPrivateDriverData);
 if(!priv||info.PrivateDriverDataSize<sizeof(VkbAllocPriv))return E_INVALIDARG;
 if(info.Flags.Primary!=priv->primary||(priv->primary&&info.VidPnSourceId!=priv->vidPnSourceId))return E_INVALIDARG;
 const bool shared=priv->kind==VKB_ALLOC_SHARED_DMAHEAP;
 const bool arena=priv->kind==VKB_ALLOC_ARENA_BO;

 D3DKMT_CREATEALLOCATION ca{};
 ca.hDevice=st->device;
 ca.NumAllocations=1;
 ca.pAllocationInfo2=&info;
 ca.Flags.CreateResource=1;
 if(shared){
  ca.Flags.CreateShared=1;
  ca.Flags.NtSecuritySharing=1;
 }
 NTSTATUS ns=D3DKMTCreateAllocation2(&ca);
 if(ns<0)return NtToHr(ns);

 if(arena){
  D3DDDI_MAKERESIDENT mr{};
  mr.hPagingQueue=st->pagingQueue;
  mr.NumAllocations=1;
  mr.AllocationList=&info.hAllocation;
  ns=D3DKMTMakeResident(&mr);
  if(ns==0x00000103){
   D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMCPU w{};
   w.hDevice=st->device;
   w.ObjectCount=1;
   w.ObjectHandleArray=&st->pagingSync;
   w.FenceValueArray=&mr.PagingFenceValue;
   ns=D3DKMTWaitForSynchronizationObjectFromCpu(&w);
  }
  if(ns<0){
   D3DKMT_DESTROYALLOCATION2 da{};
   da.hDevice=st->device;da.hResource=ca.hResource;
   const NTSTATUS dst=D3DKMTDestroyAllocation2(&da);(void)dst;
   return NtToHr(ns);
  }
 }
 st->tracks.push_back(Track{p->hResource,ca.hResource,info.hAllocation,arena});
 return S_OK;
}

inline HRESULT APIENTRY LiveDeallocate(HANDLE,const D3DDDICB_DEALLOCATE* p){
 auto* st=g_live;
 if(!st||!p)return E_INVALIDARG;
 for(auto it=st->tracks.begin();it!=st->tracks.end();++it){
  bool match=(p->hResource&&it->rt==p->hResource)||
             (!p->hResource&&p->NumAllocations==1&&p->HandleList&&it->alloc==p->HandleList[0]);
  if(!match)continue;
  if(it->arena){
   D3DKMT_EVICT ev{};
   ev.hDevice=st->device;ev.NumAllocations=1;ev.AllocationList=&it->alloc;
   const NTSTATUS est=D3DKMTEvict(&ev);(void)est;
  }
  D3DKMT_DESTROYALLOCATION2 da{};
  da.hDevice=st->device;da.hResource=it->res;
  if(!da.hResource){da.phAllocationList=&it->alloc;da.AllocationCount=1;}
  NTSTATUS ns=D3DKMTDestroyAllocation2(&da);
  st->tracks.erase(it);
  return NtToHr(ns);
 }
 return E_INVALIDARG;
}

inline HRESULT APIENTRY LiveLock(HANDLE,D3DDDICB_LOCK* p){
 auto* st=g_live;
 if(!st||!p||!p->hAllocation)return E_INVALIDARG;
 D3DKMT_LOCK2 lk{};
 lk.hDevice=st->device;lk.hAllocation=p->hAllocation;
 NTSTATUS ns=D3DKMTLock2(&lk);
 if(ns<0)return NtToHr(ns);
 p->pData=lk.pData;
 return S_OK;
}

inline HRESULT APIENTRY LiveUnlock(HANDLE,const D3DDDICB_UNLOCK* p){
 auto* st=g_live;
 if(!st||!p||!p->NumAllocations||!p->phAllocations)return E_INVALIDARG;
 for(UINT i=0;i<p->NumAllocations;i++){
  D3DKMT_UNLOCK2 ul{};
  ul.hDevice=st->device;ul.hAllocation=p->phAllocations[i];
  NTSTATUS ns=D3DKMTUnlock2(&ul);
  if(ns<0)return NtToHr(ns);
 }
 return S_OK;
}

inline HRESULT APIENTRY LiveCreateContext(HANDLE,D3DDDICB_CREATECONTEXT* p){
 auto* st=g_live;
 if(!st||!p)return E_INVALIDARG;
 D3DKMT_CREATECONTEXT cc{};
 cc.hDevice=st->device;
 cc.NodeOrdinal=p->NodeOrdinal;
 cc.EngineAffinity=p->EngineAffinity;
 cc.Flags=p->Flags;
 NTSTATUS ns=D3DKMTCreateContext(&cc);
 if(ns<0)return NtToHr(ns);
 st->kmtCtx=cc.hContext;
 st->wddmCtx=reinterpret_cast<HANDLE>(static_cast<uintptr_t>(cc.hContext));
 p->hContext=st->wddmCtx;
 p->pCommandBuffer=cc.pCommandBuffer;
 p->CommandBufferSize=cc.CommandBufferSize;
 p->pAllocationList=cc.pAllocationList;
 p->AllocationListSize=cc.AllocationListSize;
 p->pPatchLocationList=cc.pPatchLocationList;
 p->PatchLocationListSize=cc.PatchLocationListSize;
 return S_OK;
}

inline HRESULT APIENTRY LiveDestroyContext(HANDLE,const D3DDDICB_DESTROYCONTEXT* p){
 auto* st=g_live;
 if(!st||!p||!p->hContext)return E_INVALIDARG;
 D3DKMT_DESTROYCONTEXT dc{};
 dc.hContext=static_cast<D3DKMT_HANDLE>(reinterpret_cast<uintptr_t>(p->hContext));
 NTSTATUS ns=D3DKMTDestroyContext(&dc);
 if(ns>=0&&dc.hContext==st->kmtCtx){st->kmtCtx=0;st->wddmCtx=nullptr;}
 return NtToHr(ns);
}

inline HRESULT APIENTRY LiveQueryResidency(HANDLE,const D3DDDICB_QUERYRESIDENCY* p){
 auto* st=g_live;
 if(!st||!p||!p->NumAllocations||!p->HandleList||!p->pResidencyStatus)return E_INVALIDARG;
 std::vector<D3DKMT_ALLOCATIONRESIDENCYSTATUS> statuses(p->NumAllocations);
 D3DKMT_QUERYALLOCATIONRESIDENCY q{};
 q.hDevice=st->device;
 q.phAllocationList=p->HandleList;
 q.AllocationCount=p->NumAllocations;
 q.pResidencyStatus=statuses.data();
 NTSTATUS ns=D3DKMTQueryAllocationResidency(&q);
 if(ns>=0){
  for(UINT i=0;i<p->NumAllocations;i++)
   p->pResidencyStatus[i]=static_cast<D3DDDI_RESIDENCYSTATUS>(statuses[i]);
 }
 return NtToHr(ns);
}

inline bool QueryLiveSurface(State* st,D3DKMT_HANDLE alloc,VkbSurfacePkt& out){
 out={};
 out.h.size=sizeof(out);out.h.major=1;out.h.op=VKB_ESC_SURFACE_QUERY;
 out.hAllocation=alloc;
 D3DKMT_ESCAPE k{};
 k.hAdapter=st->adapter;k.hDevice=st->device;k.Type=D3DKMT_ESCAPE_DRIVERPRIVATE;
 k.pPrivateDriverData=&out;k.PrivateDriverDataSize=sizeof(out);
 return D3DKMTEscape(&k)>=0&&out.resId!=0&&out.gpuVa!=0;
}

inline HRESULT APIENTRY LivePresent(HANDLE,DXGIDDICB_PRESENT* p){
 auto* st=g_live;
 if(!st||!p||!p->hSrcAllocation||p->hContext!=st->wddmCtx)return E_INVALIDARG;
 VkbSurfacePkt src{};
 if(!QueryLiveSurface(st,p->hSrcAllocation,src))return E_FAIL;
 VkbSurfacePkt dst{};
 if(p->hDstAllocation&&!QueryLiveSurface(st,p->hDstAllocation,dst))return E_FAIL;
 ++st->presents;
 st->lastSrc=p->hSrcAllocation;
 st->lastDst=p->hDstAllocation;
 st->lastSrcRes=src.resId;
 st->lastDstRes=dst.resId;
 return S_OK;
}

inline D3DKMT_HANDLE FindResourceForRt(State* st,HANDLE rt){
 for(const auto& tr:st->tracks)if(tr.rt==rt)return tr.res;
 return 0;
}

inline int Run(D3DKMT_HANDLE adapter){
 const char* step="load-umd";
 HRESULT hr=S_OK;
 bool arenaPixels=false,clearViewOk=false,directFlipOk=false,residencyOk=false,sharedOpenOk=false,presentOk=false;
 UINT resA=0,resB=0,openedRes=0;

 HMODULE dll=LoadLibraryExW(L"vkbase_umd11.dll",nullptr,LOAD_LIBRARY_SEARCH_APPLICATION_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
 State st{};
 st.adapter=adapter;
 g_live=&st;

 do{
  if(!dll){hr=HRESULT_FROM_WIN32(GetLastError());break;}
  auto pOpen=GetProcAddress(dll,"OpenAdapter10_2");
  if(!pOpen){step="proc";hr=E_FAIL;break;}
  PFND3D10DDI_OPENADAPTER openAdapter{};
  memcpy(&openAdapter,&pOpen,sizeof openAdapter);

  step="kmt-device";
  D3DKMT_CREATEDEVICE cdev{};cdev.hAdapter=adapter;
  hr=NtToHr(D3DKMTCreateDevice(&cdev));
  if(FAILED(hr))break;
  st.device=cdev.hDevice;

  step="kmt-paging";
  D3DKMT_CREATEPAGINGQUEUE cpq{};cpq.hDevice=st.device;
  hr=NtToHr(D3DKMTCreatePagingQueue(&cpq));
  if(FAILED(hr))break;
  st.pagingQueue=cpq.hPagingQueue;st.pagingSync=cpq.hSyncObject;

  step="open-adapter";
  D3D10DDIARG_OPENADAPTER oa{};
  D3D10_2DDI_ADAPTERFUNCS af{};
  oa.hRTAdapter.handle=&st;
  oa.pAdapterFuncs_2=&af;
  hr=openAdapter(&oa);
  if(FAILED(hr))break;
  if(!af.pfnCalcPrivateDeviceSize||!af.pfnCreateDevice||!af.pfnCloseAdapter){hr=E_NOINTERFACE;break;}

  step="create-device";
  D3D10DDIARG_CALCPRIVATEDEVICESIZE sz{};
  sz.Interface=D3D11_1_DDI_INTERFACE_VERSION;
  std::vector<BYTE> devMem(af.pfnCalcPrivateDeviceSize(oa.hAdapter,&sz));

  D3DDDI_DEVICECALLBACKS cb{};
  cb.pfnEscapeCb=LiveEscape;
  cb.pfnAllocateCb=LiveAllocate;
  cb.pfnDeallocateCb=LiveDeallocate;
  cb.pfnLockCb=LiveLock;
  cb.pfnUnlockCb=LiveUnlock;
  cb.pfnCreateContextCb=LiveCreateContext;
  cb.pfnDestroyContextCb=LiveDestroyContext;
  cb.pfnQueryResidencyCb=LiveQueryResidency;

  DXGI_DDI_BASE_CALLBACKS dxcb{};
  dxcb.pfnPresentCb=LivePresent;

  D3D11DDI_CORELAYER_DEVICECALLBACKS core{};
  core.pfnSetErrorCb=[](D3D10DDI_HRTCORELAYER h,HRESULT e){
   auto* s=static_cast<State*>(h.handle);
   if(SUCCEEDED(s->error))s->error=e;
  };

  D3D11_1DDI_DEVICEFUNCS df{};
  DXGI1_2_DDI_BASE_FUNCTIONS dx{};
  D3D10DDIARG_CREATEDEVICE cd{};
  cd.hRTDevice.handle=&st;
  cd.Interface=D3D11_1_DDI_INTERFACE_VERSION;
  cd.hDrvDevice.pDrvPrivate=devMem.data();
  cd.pKTCallbacks=&cb;
  cd.p11_1DeviceFuncs=&df;
  cd.p11UMCallbacks=&core;
  cd.hRTCoreLayer.handle=&st;
  cd.DXGIBaseDDI.pDXGIBaseCallbacks=&dxcb;
  cd.DXGIBaseDDI.pDXGIDDIBaseFunctions3=&dx;
  hr=af.pfnCreateDevice(oa.hAdapter,&cd);
  if(FAILED(hr)){af.pfnCloseAdapter(oa.hAdapter);break;}
  if(!df.pfnCalcPrivateResourceSize||!df.pfnCreateResource||!df.pfnCalcPrivateRenderTargetViewSize||
     !df.pfnCreateRenderTargetView||!df.pfnClearRenderTargetView||!df.pfnClearView||
     !df.pfnResourceCopy||!df.pfnResourceMap||!df.pfnResourceUnmap||!df.pfnDiscard||
     !df.pfnCheckDirectFlipSupport||!df.pfnFlush||!df.pfnCalcPrivateOpenedResourceSize||
     !df.pfnOpenResource||!df.pfnDestroyResource||!df.pfnDestroyRenderTargetView||
     !df.pfnDestroyDevice||!dx.pfnQueryResourceResidency||!dx.pfnPresent||
     !dx.pfnRotateResourceIdentities||!dx.pfnResolveSharedResource){
   if(df.pfnDestroyDevice)df.pfnDestroyDevice(cd.hDrvDevice);
   af.pfnCloseAdapter(oa.hAdapter);
   hr=E_NOINTERFACE;
   break;
  }

  auto hDev=cd.hDrvDevice;
  auto makeTex=[&](UINT w,UINT h,UINT bind,UINT misc,DXGI_DDI_PRIMARY_DESC* prim,
                   std::vector<BYTE>& buf,D3D10DDI_HRESOURCE& out,D3D10DDI_HRTRESOURCE rt){
   D3D10DDI_MIPINFO mi{w,h,1,w,h,1};
   D3D11DDIARG_CREATERESOURCE cr{};
   cr.pMipInfoList=&mi;cr.ArraySize=1;cr.MipLevels=1;cr.SampleDesc.Count=1;
   cr.ResourceDimension=D3D10DDIRESOURCE_TEXTURE2D;
   cr.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
   cr.BindFlags=bind;cr.MiscFlags=misc;cr.pPrimaryDesc=prim;
   buf.resize(df.pfnCalcPrivateResourceSize(hDev,&cr));
   out.pDrvPrivate=buf.data();
   df.pfnCreateResource(hDev,&cr,out,rt);
  };

  step="arena-clear-copy";
  std::vector<BYTE> srcBuf,dstBuf,rtvBuf;
  D3D10DDI_HRESOURCE rSrc{},rDst{};
  D3D10DDI_HRTRESOURCE rtSrc{reinterpret_cast<HANDLE>(static_cast<uintptr_t>(1))};
  D3D10DDI_HRTRESOURCE rtDst{reinterpret_cast<HANDLE>(static_cast<uintptr_t>(2))};
  makeTex(64,64,D3D10_DDI_BIND_RENDER_TARGET,0,nullptr,srcBuf,rSrc,rtSrc);
  makeTex(64,64,D3D10_DDI_BIND_RENDER_TARGET,0,nullptr,dstBuf,rDst,rtDst);
  D3D10DDIARG_CREATERENDERTARGETVIEW rtvDesc{};
  rtvDesc.hDrvResource=rSrc;rtvDesc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
  rtvBuf.resize(df.pfnCalcPrivateRenderTargetViewSize(hDev,&rtvDesc));
  D3D10DDI_HRENDERTARGETVIEW hRtv{rtvBuf.data()};
  df.pfnCreateRenderTargetView(hDev,&rtvDesc,hRtv,{});
  FLOAT red[4]={1,0,0,1};
  df.pfnClearRenderTargetView(hDev,hRtv,red);
  FLOAT green[4]={0,1,0,1};
  D3D10_DDI_RECT subRect{0,0,8,8};
  df.pfnClearView(hDev,D3D10DDI_HT_RENDERTARGETVIEW,hRtv.pDrvPrivate,green,&subRect,1);
  df.pfnResourceCopy(hDev,rDst,rSrc);
  D3D10DDI_MAPPED_SUBRESOURCE mapped{};
  df.pfnResourceMap(hDev,rDst,0,D3D10_DDI_MAP_READ,0,&mapped);
  if(mapped.pData&&mapped.RowPitch==256){
   auto* base=static_cast<const BYTE*>(mapped.pData);
   clearViewOk=memcmp(base,"\0\xff\0\xff",4)==0;
   arenaPixels=memcmp(base+32,"\0\0\xff\xff",4)==0&&memcmp(base+8*256,"\0\0\xff\xff",4)==0;
  }
  df.pfnResourceUnmap(hDev,rDst,0);
  df.pfnDiscard(hDev,D3D10DDI_HT_RESOURCE,rDst.pDrvPrivate,nullptr,0);

  step="dxgi-surfaces";
  std::vector<BYTE> scanABuf,scanBBuf;
  D3D10DDI_HRESOURCE rScanA{},rScanB{};
  D3D10DDI_HRTRESOURCE rtA{reinterpret_cast<HANDLE>(static_cast<uintptr_t>(3))};
  D3D10DDI_HRTRESOURCE rtB{reinterpret_cast<HANDLE>(static_cast<uintptr_t>(4))};
  DXGI_DDI_PRIMARY_DESC prim{};
  makeTex(1280,720,D3D10_DDI_BIND_PRESENT,0,&prim,scanABuf,rScanA,rtA);
  makeTex(1280,720,D3D10_DDI_BIND_PRESENT,0,&prim,scanBBuf,rScanB,rtB);

  BOOL dfYes=FALSE,dfNo=TRUE;
  df.pfnCheckDirectFlipSupport(hDev,rScanA,rScanB,0,&dfYes);
  df.pfnCheckDirectFlipSupport(hDev,rScanA,rSrc,0,&dfNo);
  directFlipOk=(dfYes==TRUE&&dfNo==FALSE);

  step="residency-query";
  DXGI_DDI_HRESOURCE resList[2]={reinterpret_cast<DXGI_DDI_HRESOURCE>(rScanA.pDrvPrivate),
                                 reinterpret_cast<DXGI_DDI_HRESOURCE>(rScanB.pDrvPrivate)};
  DXGI_DDI_RESIDENCY resStatus[2]={};
  DXGI_DDI_ARG_QUERYRESOURCERESIDENCY qr{reinterpret_cast<DXGI_DDI_HDEVICE>(hDev.pDrvPrivate),resList,resStatus,2};
  residencyOk=SUCCEEDED(dx.pfnQueryResourceResidency(&qr));

  step="present-rotate";
  df.pfnFlush(hDev,0);
  DXGI_DDI_ARG_PRESENT pr{};
  pr.hDevice=reinterpret_cast<DXGI_DDI_HDEVICE>(hDev.pDrvPrivate);
  pr.hSurfaceToPresent=resList[0];
  pr.pDXGIContext=&st;
  bool p1=SUCCEEDED(dx.pfnPresent(&pr));
  resA=st.lastSrcRes;

  DXGI_DDI_ARG_ROTATE_RESOURCE_IDENTITIES rot{pr.hDevice,resList,2};
  bool rOk=SUCCEEDED(dx.pfnRotateResourceIdentities(&rot));
  bool p2=rOk&&SUCCEEDED(dx.pfnPresent(&pr));
  resB=st.lastSrcRes;

  pr.hDstResource=resList[1];
  bool p3=SUCCEEDED(dx.pfnPresent(&pr))&&st.lastDstRes==resA;
  pr.hDstResource=0;

  step="shared-open";
  D3DKMT_HANDLE kmtResA=FindResourceForRt(&st,rtA.handle);
  HANDLE ntHandle=nullptr;
  OBJECT_ATTRIBUTES objAttr{};objAttr.Length=sizeof(objAttr);
  if(kmtResA&&D3DKMTShareObjects(1,&kmtResA,&objAttr,GENERIC_ALL,&ntHandle)>=0&&ntHandle){
   D3DKMT_QUERYRESOURCEINFOFROMNTHANDLE qi{};
   qi.hDevice=st.device;qi.hNtHandle=ntHandle;
   if(D3DKMTQueryResourceInfoFromNtHandle(&qi)>=0&&qi.NumAllocations==1){
    std::vector<BYTE> pb(qi.TotalPrivateDriverDataSize),rb(qi.ResourcePrivateDriverDataSize),rtb(qi.PrivateRuntimeDataSize);
    D3DDDI_OPENALLOCATIONINFO2 openInfo{};
    D3DKMT_OPENRESOURCEFROMNTHANDLE opn{};
    opn.hDevice=st.device;opn.hNtHandle=ntHandle;opn.NumAllocations=1;
    opn.pOpenAllocationInfo2=&openInfo;
    opn.pTotalPrivateDriverDataBuffer=pb.data();opn.TotalPrivateDriverDataBufferSize=qi.TotalPrivateDriverDataSize;
    opn.pResourcePrivateDriverData=rb.data();opn.ResourcePrivateDriverDataSize=qi.ResourcePrivateDriverDataSize;
    opn.pPrivateRuntimeData=rtb.data();opn.PrivateRuntimeDataSize=qi.PrivateRuntimeDataSize;
    if(D3DKMTOpenResourceFromNtHandle(&opn)>=0&&openInfo.hAllocation){
     D3D10DDI_HRTRESOURCE rtOpened{reinterpret_cast<HANDLE>(static_cast<uintptr_t>(5))};
     st.tracks.push_back(Track{rtOpened.handle,opn.hResource,openInfo.hAllocation,false});
     D3D10DDIARG_OPENRESOURCE ddiOpen{};
     ddiOpen.NumAllocations=1;ddiOpen.pOpenAllocationInfo2=&openInfo;
     std::vector<BYTE> openBuf(df.pfnCalcPrivateOpenedResourceSize(hDev,&ddiOpen));
     D3D10DDI_HRESOURCE rOpened{openBuf.data()};
     df.pfnOpenResource(hDev,&ddiOpen,rOpened,rtOpened);
     DXGI_DDI_ARG_RESOLVESHAREDRESOURCE resolve{pr.hDevice,reinterpret_cast<DXGI_DDI_HRESOURCE>(rOpened.pDrvPrivate)};
     pr.hSurfaceToPresent=resolve.hResource;
     if(SUCCEEDED(dx.pfnResolveSharedResource(&resolve))&&SUCCEEDED(dx.pfnPresent(&pr))){
      openedRes=st.lastSrcRes;
      sharedOpenOk=(openedRes==resA||openedRes==resB);
     }
     df.pfnDestroyResource(hDev,rOpened);
    }
   }
   CloseHandle(ntHandle);
  }

  presentOk=p1&&p2&&p3&&resA!=0&&resB!=0&&resA!=resB&&st.presents==4;

  df.pfnDestroyResource(hDev,rScanB);
  df.pfnDestroyResource(hDev,rScanA);
  df.pfnDestroyRenderTargetView(hDev,hRtv);
  df.pfnDestroyResource(hDev,rDst);
  df.pfnDestroyResource(hDev,rSrc);
  df.pfnDestroyDevice(hDev);
  af.pfnCloseAdapter(oa.hAdapter);

  if(FAILED(st.error)){hr=st.error;break;}
  if(!arenaPixels||!clearViewOk||!directFlipOk||!residencyOk||!sharedOpenOk||!presentOk||
     !st.tracks.empty()||st.kmtCtx!=0){
   hr=E_FAIL;
   break;
  }
  step="none";
 }while(false);

 if(st.pagingQueue){
  D3DDDI_DESTROYPAGINGQUEUE dpq{st.pagingQueue};
  const NTSTATUS pst=D3DKMTDestroyPagingQueue(&dpq);(void)pst;
 }
 if(st.device){
  D3DKMT_DESTROYDEVICE dd{st.device};
  const NTSTATUS dst=D3DKMTDestroyDevice(&dd);(void)dst;
 }
 g_live=nullptr;
 if(dll)FreeLibrary(dll);

 const bool ok=SUCCEEDED(hr)&&strcmp(step,"none")==0;
 printf("{\"umd11_live\":%s,\"callbacks\":\"d3dkmt\",\"arena_pixels\":%s,\"clear_view\":%s,"
        "\"direct_flip\":%s,\"residency\":%s,\"shared_open\":%s,\"presents\":%u,"
        "\"res_a\":%u,\"res_b\":%u,\"opened_res\":%u,\"step\":\"%s\",\"hr\":\"0x%08lx\"}\n",
        ok?"true":"false",arenaPixels?"true":"false",clearViewOk?"true":"false",
        directFlipOk?"true":"false",residencyOk?"true":"false",sharedOpenOk?"true":"false",
        st.presents,resA,resB,openedRes,step,static_cast<unsigned long>(hr));
 return ok?0:9;
}

}
