#include "vkb.h"
#include "dma_reply.h"
#include "dma_marker.h"
#include "residency.h"
#include "../include/surface.h"
static NTSTATUS StandardImage(VkbAllocPriv* priv,u32 width,u32 height,D3DDDIFORMAT f){
 u32 dxgi=0;
 switch(f){
 case D3DDDIFMT_A8R8G8B8:dxgi=vkb::bgra8;break;
 case D3DDDIFMT_X8R8G8B8:dxgi=vkb::bgrx8;break;
 case D3DDDIFMT_A8B8G8R8:dxgi=vkb::rgba8;break;
 default:return STATUS_NOT_SUPPORTED;
 }
 if(!vkb::linear(width,height,width*4,dxgi,64ull<<20))return STATUS_INVALID_PARAMETER;
 priv->width=width;priv->height=height;priv->stride=width*4;
 auto fmt=vkb::format(dxgi);
 priv->format=fmt.virtio;priv->fourcc=fmt.fourcc;
 return STATUS_SUCCESS;
}
static NTSTATUS GetStdAlloc(HANDLE,DXGKARG_GETSTANDARDALLOCATIONDRIVERDATA* p){
 if(!p)return STATUS_INVALID_PARAMETER;
 if(!p->pAllocationPrivateDriverData){
  p->AllocationPrivateDriverDataSize=sizeof(VkbAllocPriv);
  p->ResourcePrivateDriverDataSize=0;
  return STATUS_SUCCESS;
 }
 if(p->AllocationPrivateDriverDataSize<sizeof(VkbAllocPriv))return STATUS_BUFFER_TOO_SMALL;
 auto* priv=(VkbAllocPriv*)p->pAllocationPrivateDriverData;
 RtlZeroMemory(priv,sizeof(*priv));
 priv->magic=kAllocMagic;
 priv->vidPnSourceId=D3DDDI_ID_UNINITIALIZED;
 switch(p->StandardAllocationType){
 case D3DKMDT_STANDARDALLOCATION_SHAREDPRIMARYSURFACE:
  if(!p->pCreateSharedPrimarySurfaceData)return STATUS_INVALID_PARAMETER;
  {
   auto* s=p->pCreateSharedPrimarySurfaceData;
   if(s->VidPnSourceId!=0)return STATUS_NOT_SUPPORTED;
   priv->primary=1;priv->vidPnSourceId=0;
   return StandardImage(priv,s->Width,s->Height,s->Format);
  }
 case D3DKMDT_STANDARDALLOCATION_SHADOWSURFACE:
  if(!p->pCreateShadowSurfaceData)return STATUS_INVALID_PARAMETER;
  {
   auto* s=p->pCreateShadowSurfaceData;
   auto status=StandardImage(priv,s->Width,s->Height,s->Format);
   if(NT_SUCCESS(status))s->Pitch=priv->stride;
   return status;
  }
 case D3DKMDT_STANDARDALLOCATION_STAGINGSURFACE:
  if(!p->pCreateStagingSurfaceData)return STATUS_INVALID_PARAMETER;
  {
   auto* s=p->pCreateStagingSurfaceData;
   auto status=StandardImage(priv,s->Width,s->Height,D3DDDIFMT_X8R8G8B8);
   if(NT_SUCCESS(status))s->Pitch=priv->stride;
   return status;
  }
 case D3DKMDT_STANDARDALLOCATION_GDISURFACE:
  if(!p->pCreateGdiSurfaceData)return STATUS_INVALID_PARAMETER;
  {
   auto* s=p->pCreateGdiSurfaceData;
   auto status=StandardImage(priv,s->Width,s->Height,s->Format);
   if(NT_SUCCESS(status))s->Pitch=priv->stride;
   return status;
  }
 default:
  return STATUS_NOT_SUPPORTED;
 }
}
static bool Resource(VkbDevice*d,u32 op,u32 id){
 Pair q{{op,0,0,d->ctxId},id,0};
 return Transfer(d->a,&q,sizeof q,0x1100);
}
static bool Unbind(VkbAlloc*al){
 auto d=al->ownerDev;
 bool ok=true;
 if(d&&d->a&&d->a->online&&!d->a->fault&&d->ctxReady&&d->ctxId==al->ownerCtx){
  if(al->resId){
   if(al->kind==VKB_ALLOC_ARENA_BO)ok=Resource(d,0x209,al->resId);
   ok=Resource(d,0x102,al->resId)&&ok;
  }
  if(al->hostBoId){
   BoFreeReq req{{6,sizeof(BoFreeReq),0,0},al->hostBoId,0};
   ok=Send(d,&req,sizeof req,nullptr,0)&&ok;
  }
 }
 al->hostBoId=al->resId=0;al->arenaOff=al->gpuVa=0;
 return ok;
}
static bool BindSurface(VkbAlloc* al){
 ScanoutBindReq req{{17,sizeof(ScanoutBindReq),0,0},al->hostBoId,al->resId,
                    al->width,al->height,al->stride,al->fourcc,0};
 ScanoutBindRsp rsp{};
 return Send(al->ownerDev,&req,sizeof req,&rsp,sizeof rsp)&&rsp.len==sizeof rsp&&!rsp.ret;
}
static void LogBindFail(Adapter* a,u32 step,u32 ctx,u64 off,u64 sz){
 InterlockedExchange(&a->lastBindFail,static_cast<LONG>(step));
 RtlWriteRegistryValue(RTL_REGISTRY_SERVICES,L"vkbase\\Parameters",L"LastBindFail",REG_DWORD,&step,sizeof(step));
 RtlWriteRegistryValue(RTL_REGISTRY_SERVICES,L"vkbase\\Parameters",L"LastBindCtx",REG_DWORD,&ctx,sizeof(ctx));
 ULONG offLo=(ULONG)off,szLo=(ULONG)sz;
 RtlWriteRegistryValue(RTL_REGISTRY_SERVICES,L"vkbase\\Parameters",L"LastBindOff",REG_DWORD,&offLo,sizeof(offLo));
 RtlWriteRegistryValue(RTL_REGISTRY_SERVICES,L"vkbase\\Parameters",L"LastBindSize",REG_DWORD,&szLo,sizeof(szLo));
}
static bool Bind(VkbAlloc*al,u64 offset){
 auto d=al->ownerDev;
 auto a=d->a;
 bool shared=al->kind==VKB_ALLOC_SHARED_DMAHEAP;
 if(!d->ctxReady||d->ctxId!=al->ownerCtx||!a->online||a->fault){
  LogBindFail(a,1,al->ownerCtx,offset,al->size);return false;
 }
 if(shared){
  BoAllocReq req{{5,sizeof(BoAllocReq),0,0},al->size,kBoFlagScanoutDmaHeap,0};
  BoAllocRsp rsp{};
  if(!Send(d,&req,sizeof req,&rsp,sizeof rsp)||
     !AcceptDmaReply(rsp,al->size,[d](u32 id){
      BoFreeReq cleanup{{6,sizeof(BoFreeReq),0,0},id,0};
      Send(d,&cleanup,sizeof cleanup,nullptr,0);
     })){
   LogBindFail(a,2,d->ctxId,offset,al->size);return false;
  }
  al->hostBoId=rsp.bo_id;
 }
 u32 res=InterlockedIncrement(&a->nextResId);
 Blob b{{0x10c,0,0,d->ctxId},res,2,shared?4u:1u,0,shared?kBlobIdDmaHeap|al->hostBoId:res,al->size};
 if(!Transfer(a,&b,sizeof b,0x1100)){
  LogBindFail(a,3,d->ctxId,offset,al->size);Unbind(al);return false;
 }
 al->resId=res;
 Map m{{0x208,0,0,d->ctxId},res,0,offset};
 if(!shared&&!Transfer(a,&m,sizeof m,0x1106)){
  LogBindFail(a,4,d->ctxId,offset,al->size);Unbind(al);return false;
 }
 u64 bytes=0;
 if(!ResourceVa(d,res,&al->arenaOff,&al->gpuVa,&bytes)){
  LogBindFail(a,5,d->ctxId,offset,al->size);Unbind(al);return false;
 }
 if(bytes<al->size||!al->gpuVa||(!shared&&(al->arenaOff!=offset||al->gpuVa!=d->arenaGpuVa+offset))){
  LogBindFail(a,6,d->ctxId,offset,al->size);Unbind(al);return false;
 }
 if(shared&&al->dxgiFormat&&!BindSurface(al)){
  LogBindFail(a,7,d->ctxId,offset,al->size);Unbind(al);return false;
 }
 return true;
}
// Tokens survive deferred flips without retaining a pool pointer (ABA).
static volatile LONG64 serial;
HANDLE NewToken(){return (HANDLE)(ULONG_PTR(InterlockedIncrement64(&serial))<<3);}
static VkbOpenAlloc* OpenByToken(VkbDevice*d,HANDLE h){
 for(auto l=d->opens.Flink;l!=&d->opens;l=l->Flink){
  auto o=CONTAINING_RECORD(l,VkbOpenAlloc,link);
  if(o->token==h)return o;
 }
 return nullptr;
}
static VkbAlloc* ByToken(Adapter*a,HANDLE h){
 for(auto l=a->allocations.Flink;l!=&a->allocations;l=l->Flink){
  auto al=CONTAINING_RECORD(l,VkbAlloc,link);
  if(al->token==h)return al;
 }
 return nullptr;
}
VkbAlloc* Allocation(Adapter*a,HANDLE h){
 if(auto al=ByToken(a,h))return al;
 for(auto l=a->devices.Flink;l!=&a->devices;l=l->Flink){
  if(auto o=OpenByToken(CONTAINING_RECORD(l,VkbDevice,link),h))return o->alloc;
 }
 return nullptr;
}
NTSTATUS Residency(Adapter*a,DXGKARG_BUILDPAGINGBUFFER*p){
 AdapterPin lifetime(a);if(!lifetime.a)return STATUS_SUCCESS;
 auto& n=p->NotifyResidency;
 if(KeGetCurrentIrql()>APC_LEVEL)return STATUS_SUCCESS;
 DeviceLock guard(a);
 auto al=Allocation(a,n.hAllocation);
 if(!al||al->kind!=VKB_ALLOC_ARENA_BO)return STATUS_SUCCESS;
 if(!n.Resident){
  Unbind(al);
  return STATUS_SUCCESS;
 }
 u64 off=n.PhysicalAddress.SegmentOffset;
 if(!ArenaRange(n.PhysicalAddress.SegmentId,off,al->size,ArenaBytes(a),PAGE_SIZE)){
  // Do not expose the old VA after a failed relocation.
  if(al->resId)Unbind(al);
  return STATUS_SUCCESS;
 }
 if(al->resId&&al->arenaOff==off+kArenaBase)return STATUS_SUCCESS;
 if(al->resId&&!Unbind(al))return STATUS_SUCCESS;
 // NotifyResidency failure triggers fatal 0x10E(0xB) in dxgmms2; leave resId=0
 // so QueryBo fails cleanly in userspace instead of crashing the OS.
 Bind(al,kArenaBase+off);
 return STATUS_SUCCESS;
}
static void FreeAlloc(Adapter*a,VkbAlloc*al){
 if(!al)return;
 if(a->activePrimary==al){
  a->freedPrimary=al->resId;
  if(a->online&&!a->fault)ApplyScanout(a,nullptr,false);
  SetActivePrimary(a,nullptr);
 }
 for(auto dl=a->devices.Flink;dl!=&a->devices;dl=dl->Flink){
  auto dev=CONTAINING_RECORD(dl,VkbDevice,link);
  bool detached=false;
  for(auto ol=dev->opens.Flink;ol!=&dev->opens;){
   auto o=CONTAINING_RECORD(ol,VkbOpenAlloc,link);
   ol=ol->Flink;
   if(o->alloc!=al)continue;
   if(!detached&&o->attached&&dev->ctxReady&&a->online&&!a->fault&&al->resId){Resource(dev,0x203,al->resId);detached=true;}
   // Query-only opens have no corresponding DxgkDdiCloseAllocation.
   if(o->queryOnly){RemoveEntryList(&o->link);ExFreePool(o);}
   else{o->attached=false;o->gpuVa=0;o->alloc=nullptr;}
  }
 }
 RemoveEntryList(&al->link);
 if(al->ownerDev){Unbind(al);DropDevice(al->ownerDev);}
 else if(al->primary)DestroyDmaHeapScanout(a,al);
 al->magic=0;ExFreePool(al);
}
void FreeAll(Adapter*a){
 while(!IsListEmpty(&a->allocations))FreeAlloc(a,CONTAINING_RECORD(a->allocations.Flink,VkbAlloc,link));
}
static NTSTATUS CreateAlloc(HANDLE ctx,DXGKARG_CREATEALLOCATION*p){
 if(KeGetCurrentIrql()>APC_LEVEL)return STATUS_INVALID_DEVICE_STATE;
 AdapterPin lifetime((Adapter*)ctx);if(!lifetime.a)return STATUS_DELETE_PENDING;
 if(!p||!p->NumAllocations||!p->pAllocationInfo)return STATUS_INVALID_PARAMETER;
 auto a=(Adapter*)ctx;
 DeviceLock guard(a);
 if(!a->online||a->fault)return STATUS_DEVICE_NOT_READY;
 NTSTATUS error=STATUS_INSUFFICIENT_RESOURCES;
 UINT i=0;
 for(;i<p->NumAllocations;i++){
  auto& info=p->pAllocationInfo[i];
  VkbAllocPriv priv{};
  if(info.pPrivateDriverData&&info.PrivateDriverDataSize>=32){
   RtlCopyMemory(&priv,info.pPrivateDriverData,info.PrivateDriverDataSize>=sizeof priv?sizeof priv:32);
   if(priv.magic!=kAllocMagic)priv={};
  }
  VkbDevice*d=nullptr;
  const bool image=priv.kind==VKB_ALLOC_SHARED_DMAHEAP&&
    (priv.width||priv.height||priv.stride||priv.format||priv.fourcc||priv.primary);
  if(priv.kind){
   if(priv.kind>2||(priv.primary&&!image)||(image&&!vkb::valid(priv))||!priv.boSize||priv.boSize%PAGE_SIZE||priv.reserved||
     (priv.boFlags&~7u)||priv.boSize>(priv.kind==1?ArenaBytes(a):64ULL<<20)){
    if(image){++a->rejectedImages;a->rejectedFormat=priv.format;}
    error=STATUS_INVALID_PARAMETER;break;
   }
   d=FindDevice(a,nullptr,priv.ctxId);
   if(!d){error=STATUS_ACCESS_DENIED;break;}
  }
  u32 dxgi=0;
  if(image){
   dxgi=priv.format;
   auto fmt=vkb::format(dxgi);
   priv.format=fmt.virtio;priv.fourcc=fmt.fourcc;
  }else if(!priv.kind&&priv.magic){
   dxgi=priv.format==kFmtB8G8R8A8?vkb::bgra8:vkb::bgrx8;
   if(priv.format==vkb::format(vkb::rgba8).virtio)dxgi=vkb::rgba8;
   if(priv.primary>1||(priv.primary&&priv.vidPnSourceId)||priv.format!=vkb::format(dxgi).virtio||
      priv.fourcc!=vkb::format(dxgi).fourcc||
      !vkb::linear(priv.width,priv.height,priv.stride,dxgi,64ull<<20)){
    error=STATUS_INVALID_PARAMETER;break;
   }
  }
  auto al=(VkbAlloc*)ExAllocatePool2(POOL_FLAG_NON_PAGED,sizeof(VkbAlloc),'lAkV');
  if(!al)break;
  InsertTailList(&a->allocations,&al->link);
  al->magic=kAllocMagic;al->d3dFmt=D3DDDIFMT_A8R8G8B8;
  al->dxgiFormat=dxgi;
  if(dxgi==vkb::rgba8)al->d3dFmt=D3DDDIFMT_A8B8G8R8;
  if(dxgi==vkb::bgrx8)al->d3dFmt=D3DDDIFMT_X8R8G8B8;
  al->primary=priv.primary!=0;al->width=priv.width;al->height=priv.height;
  al->stride=priv.stride;al->format=priv.format;al->fourcc=priv.fourcc;
  al->vidPnSourceId=priv.magic?priv.vidPnSourceId:D3DDDI_ID_UNINITIALIZED;
  al->ownerDev=d;al->kind=priv.kind;al->boFlags=priv.boFlags;
  if(d){d->refCount++;al->ownerCtx=d->ctxId;al->size=priv.boSize;}
  else{
   al->size=(u64(al->stride)*al->height+PAGE_SIZE-1)&~u64(PAGE_SIZE-1);
   if(!al->size)al->size=PAGE_SIZE;
  }
  if((!d&&al->primary&&!CreateDmaHeapScanout(a,al))||
     (al->kind==VKB_ALLOC_SHARED_DMAHEAP&&!Bind(al,0))){FreeAlloc(a,al);break;}
  if(al->primary){if(d)++a->clientPrimaries;else ++a->standardPrimaries;}
  bool arena=priv.kind==VKB_ALLOC_ARENA_BO;
  info.hAllocation=al->token=NewToken();info.Size=al->size;info.Alignment=PAGE_SIZE;
  info.SupportedReadSegmentSet=info.SupportedWriteSegmentSet=arena?2:1;
  info.EvictionSegmentSet=0;info.PreferredSegment.Value=arena?2:1;
  info.HintedBank.Value=0;
  info.AllocationPriority=al->primary?D3DDDI_ALLOCATIONPRIORITY_MAXIMUM:D3DDDI_ALLOCATIONPRIORITY_NORMAL;
  info.Flags.Value=0;info.Flags.CpuVisible=!al->primary&&al->kind!=VKB_ALLOC_SHARED_DMAHEAP;
  // VidPn needs a segment address for flip completion, even for imported DMA surfaces.
  info.Flags.AccessedPhysically=arena||al->primary;
  info.Flags.ExplicitResidencyNotification=arena;
 }
 if(i==p->NumAllocations)return STATUS_SUCCESS;
 while(i){
  auto& info=p->pAllocationInfo[--i];FreeAlloc(a,ByToken(a,info.hAllocation));info.hAllocation=nullptr;
 }
 return error;
}
static NTSTATUS DestroyAlloc(HANDLE ctx,const DXGKARG_DESTROYALLOCATION*p){
 if(KeGetCurrentIrql()>APC_LEVEL)return STATUS_INVALID_DEVICE_STATE;
 AdapterPin lifetime((Adapter*)ctx);if(!lifetime.a)return STATUS_DELETE_PENDING;
 if(!p)return STATUS_INVALID_PARAMETER;
 auto a=(Adapter*)ctx;DeviceLock guard(a);
 for(UINT i=0;i<p->NumAllocations;i++){
  auto al=ByToken(a,p->pAllocationList[i]);
  if(al&&al->magic==kAllocMagic)FreeAlloc(a,al);
 }
 return STATUS_SUCCESS;
}
static VkbAlloc* Lookup(Adapter*a,D3DKMT_HANDLE h){
 DXGKARGCB_GETHANDLEDATA g{};
 g.hObject=h;g.Type=DXGK_HANDLE_ALLOCATION;
 // DeviceLock pins the live allocation list across callback release.
 auto raw=a->dx.DxgkCbGetHandleData(&g);
 TraceReg(L"LookupHandle",h);
 TraceReg(L"LookupResult",raw?1:0);
 DXGKARGCB_RELEASEHANDLEDATA release{};
 release.Type=g.Type;
 if(!raw&&a->dx.DxgkCbAcquireHandleData&&a->dx.DxgkCbReleaseHandleData)
  raw=a->dx.DxgkCbAcquireHandleData(&g,&release.ReleaseHandle);
 VkbAlloc* found=nullptr;
 for(auto l=a->allocations.Flink;raw&&l!=&a->allocations;l=l->Flink){
  auto al=CONTAINING_RECORD(l,VkbAlloc,link);
  if(al->token==raw&&al->magic==kAllocMagic){found=al;break;}
 }
 if(release.ReleaseHandle)a->dx.DxgkCbReleaseHandleData(release);
 TraceReg(L"LookupMagic",found?found->magic:0);
 return found;
}
static void ReleaseOpen(VkbOpenAlloc*o){
 RemoveEntryList(&o->link);
 if(o->attached&&o->alloc&&o->dev->ctxReady&&o->dev->a->online&&!o->dev->a->fault){
  bool last=true;
  for(auto l=o->dev->opens.Flink;l!=&o->dev->opens;l=l->Flink){
   auto other=CONTAINING_RECORD(l,VkbOpenAlloc,link);
   if(other->attached&&other->alloc==o->alloc){last=false;break;}
  }
  if(last&&o->alloc->resId)Resource(o->dev,0x203,o->alloc->resId);
 }
 o->magic=0;ExFreePool(o);
}
void CloseOpens(VkbDevice*d){
 while(!IsListEmpty(&d->opens))ReleaseOpen(CONTAINING_RECORD(d->opens.Flink,VkbOpenAlloc,link));
}
static bool Attach(VkbOpenAlloc*o){
 auto d=o->dev;
 auto al=o->alloc;
 if(!al)return false;
 if(o->attached)return true;
 if(!d->ctxReady||!al->resId||!(al->kind==VKB_ALLOC_SHARED_DMAHEAP||
    (!al->ownerDev&&al->primary)))return false;
 for(auto i=d->opens.Flink;i!=&d->opens;i=i->Flink){
  auto other=CONTAINING_RECORD(i,VkbOpenAlloc,link);
  if(other->alloc==al&&other->attached){
   o->gpuVa=other->gpuVa;o->attached=true;return true;
  }
 }
 if(!Resource(d,0x202,al->resId))return false;
 u64 offset=0,bytes=0;
 if(!ResourceVa(d,al->resId,&offset,&o->gpuVa,&bytes)||!o->gpuVa||bytes<al->size){
  Resource(d,0x203,al->resId);return false;
 }
 o->attached=true;
 return true;
}
static VkbOpenAlloc* CreateOpen(VkbDevice*d,VkbAlloc*al,bool queryOnly){
 auto o=(VkbOpenAlloc*)ExAllocatePool2(POOL_FLAG_NON_PAGED,sizeof(VkbOpenAlloc),'oBkV');
 if(!o)return nullptr;
 o->magic=kOpenAllocMagic;o->alloc=al;o->dev=d;o->token=NewToken();o->queryOnly=queryOnly;
 InsertTailList(&d->opens,&o->link);
 return o;
}
static NTSTATUS OpenAlloc(HANDLE h,const DXGKARG_OPENALLOCATION*p){
 if(!p)return STATUS_INVALID_PARAMETER;
 if(KeGetCurrentIrql()>APC_LEVEL)return STATUS_INVALID_DEVICE_STATE;
 DevicePin pin(h);
 if(!pin.a)return STATUS_INVALID_HANDLE;
 DeviceLock guard(pin.a);
 auto d=pin.resolve(h);
 if(!d)return STATUS_INVALID_HANDLE;
 UINT i=0;
 for(;i<p->NumAllocations;i++){
  auto& item=p->pOpenAllocation[i];
  TraceReg(L"OpenFlags",p->Flags.Value);
  auto al=Lookup(d->a,item.hAllocation);
  if(!al)break;
  auto o=CreateOpen(d,al,false);
  if(!o)break;
  if(al->ownerDev&&al->ownerDev!=d&&(al->kind!=VKB_ALLOC_SHARED_DMAHEAP||(d->ctxReady&&!Attach(o)))){ReleaseOpen(o);break;}
  item.hDeviceSpecificAllocation=o->token;
 }
 if(i==p->NumAllocations)return STATUS_SUCCESS;
 while(i){
  auto& item=p->pOpenAllocation[--i];
  ReleaseOpen(OpenByToken(d,item.hDeviceSpecificAllocation));item.hDeviceSpecificAllocation=nullptr;
 }
 return STATUS_INVALID_HANDLE;
}
static NTSTATUS CloseAlloc(HANDLE h,const DXGKARG_CLOSEALLOCATION*p){
 if(!p)return STATUS_INVALID_PARAMETER;
 if(KeGetCurrentIrql()>APC_LEVEL)return STATUS_INVALID_DEVICE_STATE;
 DevicePin pin(h);
 if(!pin.a)return STATUS_INVALID_HANDLE;
 DeviceLock guard(pin.a);
 auto d=pin.resolve(h);
 if(!d)return STATUS_INVALID_HANDLE;
 for(UINT i=0;i<p->NumAllocations;i++){
  auto o=OpenByToken(d,p->pOpenHandleList[i]);
  if(o&&o->magic==kOpenAllocMagic&&o->dev==d)ReleaseOpen(o);
 }
 return STATUS_SUCCESS;
}
NTSTATUS QueryBo(VkbDevice*d,VkbBoQueryPkt*p){
 if(!p->hAllocation&&!p->resId)return STATUS_INVALID_PARAMETER;
 auto target=p->hAllocation?Lookup(d->a,p->hAllocation):nullptr;
 if(p->hAllocation&&!target)return STATUS_INVALID_HANDLE;
 auto matches=[&](VkbAlloc*al){return target?target==al:al->resId==p->resId;};
 auto report=[&](VkbAlloc*al,u64 va){
  p->gpuVa=va;p->resId=al->resId;p->size=al->size;p->kind=al->kind;
  p->hostBoId=al->ownerDev==d?al->hostBoId:0;p->arenaOffset=al->arenaOff;
 };
 for(auto l=d->opens.Flink;l!=&d->opens;l=l->Flink){
  auto o=CONTAINING_RECORD(l,VkbOpenAlloc,link);
  if(o->alloc&&matches(o->alloc)){
   if(!QueryReady(*o->alloc,d))return STATUS_DEVICE_NOT_READY;
   if(o->alloc->ownerDev!=d&&!Attach(o))return STATUS_IO_DEVICE_ERROR;
   report(o->alloc,o->attached?o->gpuVa:o->alloc->gpuVa);return STATUS_SUCCESS;}
 }
 for(auto l=d->a->allocations.Flink;l!=&d->a->allocations;l=l->Flink){
  auto al=CONTAINING_RECORD(l,VkbAlloc,link);
  if(al->ownerDev==d&&al->ownerCtx==d->ctxId&&matches(al)){
   if(!QueryReady(*al,d))return STATUS_DEVICE_NOT_READY;
   report(al,al->gpuVa);return STATUS_SUCCESS;
  }
 }
 return STATUS_INVALID_HANDLE;
}
static VkbOpenAlloc* FindOpen(VkbDevice*d,VkbAlloc*al){
 for(auto l=d->opens.Flink;l!=&d->opens;l=l->Flink){
  auto o=CONTAINING_RECORD(l,VkbOpenAlloc,link);
  if(o->alloc==al)return o;
 }
 return nullptr;
}
static bool ProcessHoldsSurface(VkbDevice*d,VkbAlloc*al){
 auto head=&d->a->devices;
 for(auto l=head->Flink;l!=head;l=l->Flink){
  auto dev=CONTAINING_RECORD(l,VkbDevice,link);
  if(!dev->closing&&dev->ownerPid==d->ownerPid&&(dev==al->ownerDev||FindOpen(dev,al)))return true;
 }
 return false;
}
NTSTATUS QuerySurface(VkbDevice*d,VkbSurfacePkt*p){
 if(!d||!p||!p->hAllocation||p->reserved)return STATUS_INVALID_PARAMETER;
 auto al=Lookup(d->a,p->hAllocation);
 if(!al||!al->dxgiFormat||!al->resId)return STATUS_INVALID_HANDLE;
 if(al->kind!=VKB_ALLOC_SHARED_DMAHEAP&&(al->ownerDev||!al->primary))return STATUS_ACCESS_DENIED;
 u64 va=0;
 if(al->ownerDev==d&&al->ownerCtx==d->ctxId)va=al->gpuVa;
 else{
  // A sibling runtime device can hold the surface in a different host context.
  auto o=FindOpen(d,al);
  if(!o){
   if(!ProcessHoldsSurface(d,al))return STATUS_ACCESS_DENIED;
   o=CreateOpen(d,al,true);
   if(!o)return STATUS_INSUFFICIENT_RESOURCES;
  }
  if(!Attach(o)){
   if(o->queryOnly)ReleaseOpen(o);
   return STATUS_IO_DEVICE_ERROR;
  }
  va=o->gpuVa;
 }
 if(!va)return STATUS_ACCESS_DENIED;
 p->gpuVa=va;p->size=al->size;p->resId=al->resId;p->primary=al->primary;
 p->width=al->width;p->height=al->height;p->stride=al->stride;p->dxgiFormat=al->dxgiFormat;
 return STATUS_SUCCESS;
}
static NTSTATUS DescribeAlloc(HANDLE ctx,DXGKARG_DESCRIBEALLOCATION* p){
 if(KeGetCurrentIrql()>APC_LEVEL)return STATUS_INVALID_DEVICE_STATE;
 AdapterPin lifetime((Adapter*)ctx);if(!lifetime.a)return STATUS_DELETE_PENDING;
 if(!p||!p->hAllocation)return STATUS_INVALID_PARAMETER;
 auto a=(Adapter*)ctx;DeviceLock guard(a);
 auto* al=Allocation(a,p->hAllocation);
 if(!al||al->magic!=kAllocMagic)return STATUS_INVALID_PARAMETER;
 p->Width=al->width?al->width:1280;
 p->Height=al->height?al->height:720;
 p->Format=al->d3dFmt;
 p->MultisampleMethod={0,0};
 p->RefreshRate={60,1};
 p->PrivateDriverFormatAttribute=0;
 p->Flags.Value=0;
 p->Rotation=D3DDDI_ROTATION_IDENTITY;
 return STATUS_SUCCESS;
}
static NTSTATUS ValidateMmioFlip(Adapter* a,const DXGKARG_PRESENT* p){
 if(!p->pAllocationList||KeGetCurrentIrql()>APC_LEVEL)return STATUS_INVALID_PARAMETER;
 auto token=p->pAllocationList[DXGK_PRESENT_SOURCE_INDEX].hDeviceSpecificAllocation;
 if(!token)return STATUS_INVALID_PARAMETER;
 AdapterPin lifetime(a);if(!lifetime.a)return STATUS_DELETE_PENDING;
 DeviceLock guard(a);
 auto al=Allocation(a,token);
 if(!al||!al->primary||!al->dxgiFormat)return STATUS_INVALID_PARAMETER;
 return EnsureScanout(a,al)?STATUS_SUCCESS:STATUS_DEVICE_NOT_READY;
}
static NTSTATUS PresentDdi(HANDLE ctx,DXGKARG_PRESENT* p){
 if(!ctx||!p)return STATUS_INVALID_PARAMETER;
 // CreateCtx returns the adapter as hContext.
 auto a=static_cast<Adapter*>(ctx);
 InterlockedIncrement(&a->presents);
 if(p->Flags.Flip)InterlockedIncrement(&a->flipsRequested);
 if(p->Flags.Blt)InterlockedIncrement(&a->blts);
 // VidPn owns flip timing. Never switch scanout while constructing DMA.
 // Mesa flushes rendering before pfnPresentCb for both present models.
 NTSTATUS status=STATUS_NOT_SUPPORTED;
 if(p->Flags.Flip||p->Flags.Blt){
  status=IsMmioFlip(p)?ValidateMmioFlip(a,p):EmitDmaMarker(p);
 }
 if(!NT_SUCCESS(status))InterlockedIncrement(&a->presentErrors);
 return status;
}
static NTSTATUS RenderDdi(HANDLE,DXGKARG_RENDER* p){
 return EmitDmaMarker(p);
}
static NTSTATUS PatchDdi(HANDLE,const DXGKARG_PATCH*){return STATUS_SUCCESS;}
static NTSTATUS GetScanLineDdi(HANDLE ctx,DXGKARG_GETSCANLINE* p){
 if(!ctx||!p||p->VidPnTargetId!=0)return STATUS_INVALID_PARAMETER;
 auto a=static_cast<Adapter*>(ctx);
 if(!a->online||a->fault)return STATUS_DEVICE_NOT_READY;
 const u32 height=ReadUInt32NoFence(&a->dispH);
 if(!height)return STATUS_DEVICE_NOT_READY;
 ULONGLONG counter=0;
 const u32 line=VirtualLine(KeQueryInterruptTimePrecise(&counter),height);
 p->InVerticalBlank=line>=height?TRUE:FALSE;
 p->ScanLine=line>=height?0u:line;
 return STATUS_SUCCESS;
}
void InstallAlloc(DRIVER_INITIALIZATION_DATA& d){
 d.DxgkDdiGetStandardAllocationDriverData=GetStdAlloc;
 d.DxgkDdiCreateAllocation=CreateAlloc;
 d.DxgkDdiDestroyAllocation=DestroyAlloc;
 d.DxgkDdiDescribeAllocation=DescribeAlloc;
 d.DxgkDdiOpenAllocation=OpenAlloc;
 d.DxgkDdiCloseAllocation=CloseAlloc;
 d.DxgkDdiPresent=PresentDdi;
 d.DxgkDdiRender=RenderDdi;
 d.DxgkDdiPatch=PatchDdi;
 d.DxgkDdiGetScanLine=GetScanLineDdi;
}
