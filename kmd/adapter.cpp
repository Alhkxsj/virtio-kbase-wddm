#include "vkb.h"
#include <ntstrsafe.h>
static volatile LONG gDebugTrace=0;
static bool ReadOption(PWSTR name){
 ULONG val=0,def=0;
 RTL_QUERY_REGISTRY_TABLE tbl[2]={};
 tbl[0].Flags=RTL_QUERY_REGISTRY_DIRECT|RTL_QUERY_REGISTRY_TYPECHECK;
 tbl[0].Name=name;
 tbl[0].EntryContext=&val;
 tbl[0].DefaultType=(REG_DWORD<<RTL_QUERY_REGISTRY_TYPECHECK_SHIFT)|REG_DWORD;
 tbl[0].DefaultData=&def;
 tbl[0].DefaultLength=sizeof(def);
 return NT_SUCCESS(RtlQueryRegistryValues(RTL_REGISTRY_SERVICES,L"vkbase\\Parameters",tbl,nullptr,nullptr))&&val!=0;
}
void InitDebugTrace(){
 WCHAR name[]=L"DebugTrace";
 if(ReadOption(name)){
  InterlockedExchange(&gDebugTrace,1);
 }
}
void TraceReg(PCWSTR name, ULONG value){
 if(InterlockedCompareExchange(&gDebugTrace,0,0)&&KeGetCurrentIrql()==PASSIVE_LEVEL){
  RtlWriteRegistryValue(RTL_REGISTRY_SERVICES,L"vkbase\\Parameters",name,REG_DWORD,&value,sizeof(value));
 }
}
// Never wait on the adapter mutex under this lock. Pin the adapter first,
// then revalidate the device in its live list after acquiring DeviceLock.
static KSPIN_LOCK registryLock;
static LIST_ENTRY registry={&registry,&registry};
DevicePin::DevicePin(HANDLE h):a(nullptr){
 KIRQL old;
 KeAcquireSpinLock(&registryLock,&old);
 for(auto l=registry.Flink;l!=&registry;l=l->Flink){
  auto d=CONTAINING_RECORD(l,VkbDevice,registry);
  if(d->token==h){
   if(ExAcquireRundownProtection(&d->a->users))a=d->a;
   break;
  }
 }
 KeReleaseSpinLock(&registryLock,old);
}
VkbDevice* DevicePin::resolve(HANDLE h){
 for(auto l=a->devices.Flink;l!=&a->devices;l=l->Flink){
  auto d=CONTAINING_RECORD(l,VkbDevice,link);
  if(d->token==h&&!d->closing)return d;
 }
 return nullptr;
}
static KDEFERRED_ROUTINE FenceDpcRoutine;
static NTSTATUS Add(PDEVICE_OBJECT p, PVOID* out){
 TraceReg(L"TraceStage",1);
 auto a=(Adapter*)ExAllocatePool2(POOL_FLAG_NON_PAGED,sizeof(Adapter),'abkV');
 if(!a)return STATUS_INSUFFICIENT_RESOURCES;
 InitializeListHead(&a->devices);InitializeListHead(&a->allocations);
 WCHAR option[]=L"HardwareCursor";
 a->cursorEnabled=ReadOption(option);
 a->nextCtxId=1;a->shmemSlotMask[0]=1;
 ExInitializeRundownProtection(&a->users);
 KeInitializeSpinLock(&a->fenceLock);
 KeInitializeEvent(&a->fenceIdle,NotificationEvent,TRUE);
 KeInitializeDpc(&a->fenceDpc,FenceDpcRoutine,a);
 KeInitializeEvent(&a->flipEvent,SynchronizationEvent,FALSE);
 KeInitializeMutex(&a->powerLock,0);
 KeInitializeMutex(&a->lock,0);a->pdo=p;a->nextResId=16;*out=a;return STATUS_SUCCESS;
}
struct PowerLock {
 Adapter* a;
 explicit PowerLock(Adapter* p):a(p){KeWaitForSingleObject(&a->powerLock,Executive,KernelMode,FALSE,nullptr);}
 ~PowerLock(){KeReleaseMutex(&a->powerLock,FALSE);}
};
static NTSTATUS Restart(PVOID ctx){
 auto a=(Adapter*)ctx;
 PowerLock power(a);
 NTSTATUS s=STATUS_SUCCESS;
 {
  DeviceLock guard(a);
  if(a->online)return STATUS_SUCCESS;
  a->fault=0;a->prefix=a->issued=a->seq=0;
  InterlockedExchange(&a->pending,0);
  InterlockedExchange(&a->flipPending,0);
  InterlockedExchange(&a->lastBindFail,0);
  TraceReg(L"TraceStage",2);
  s=Pci(a);
  TraceReg(L"TracePci",(ULONG)s);
  if(NT_SUCCESS(s)){
   TraceReg(L"TraceStage",3);
   s=Init(a);
   TraceReg(L"TraceInit",(ULONG)s);
  }
  if(NT_SUCCESS(s))s=StartWorker(a);
  if(!NT_SUCCESS(s)){
   if(!Shutdown(a))s=STATUS_IO_TIMEOUT;
  }
  else{
   a->visible=true; // Honor address updates before the first visibility callback.
   InterlockedExchange(&a->online,1);
   TraceReg(L"TraceStage",4);
   TraceReg(L"TraceGpuId",a->info.gpu);
  }
 }
 if(!NT_SUCCESS(s))StopWorker(a);
 return s;
}
static NTSTATUS Start(PVOID ctx,DXGK_START_INFO*,DXGKRNL_INTERFACE* dx,ULONG* v,ULONG* c){
 auto a=(Adapter*)ctx;a->dx=*dx;
 *v=*c=1;return Restart(ctx);
}
static NTSTATUS Stop(PVOID ctx){
 auto a=(Adapter*)ctx;
 PowerLock power(a);
 TraceReg(L"TraceStop",1);
 StopWorker(a);
 KeWaitForSingleObject(&a->lock,Executive,KernelMode,FALSE,nullptr);
 ++a->stops;
 // Context IDs, mappings and imports cease to exist on transport reset.
 // Keep OS handles valid for late close/destroy, never recycle stale host IDs.
 for(auto l=a->devices.Flink;l!=&a->devices;l=l->Flink){
  auto d=CONTAINING_RECORD(l,VkbDevice,link);
  for(auto i=d->opens.Flink;i!=&d->opens;i=i->Flink){
   auto o=CONTAINING_RECORD(i,VkbOpenAlloc,link);
   o->attached=false;o->gpuVa=0;
  }
  ReleaseHost(d);
 }
 for(auto l=a->allocations.Flink;l!=&a->allocations;l=l->Flink){
  auto al=CONTAINING_RECORD(l,VkbAlloc,link);
  al->resId=al->hostBoId=0;
  al->gpuVa=al->arenaOff=0;
 }
 WriteUInt32NoFence(&a->info.scanoutResId,0);
 a->info.scanoutVa=0;
 const bool reset=Shutdown(a);
 KeReleaseMutex(&a->lock,FALSE);
 return reset?STATUS_SUCCESS:STATUS_IO_TIMEOUT;
}
static NTSTATUS Remove(PVOID ctx){
 auto a=(Adapter*)ctx;
 Stop(ctx);
 ExWaitForRundownProtectionRelease(&a->users);
 {
  DeviceLock guard(a);
  FreeAll(a);
  while(!IsListEmpty(&a->devices)){
   auto d=CONTAINING_RECORD(a->devices.Flink,VkbDevice,link);
   CloseOpens(d);d->refCount=1;DropDevice(d);
  }
 }
 ExFreePool(a);return STATUS_SUCCESS;
}
static NTSTATUS Power(PVOID ctx,ULONG uid,DEVICE_POWER_STATE state,POWER_ACTION){
 if(uid!=DISPLAY_ADAPTER_HW_ID)return STATUS_SUCCESS;
 if(state==PowerDeviceD0)return Restart(ctx);
 return Stop(ctx);
}
static NTSTATUS StopAndRelease(PVOID,D3DDDI_VIDEO_PRESENT_TARGET_ID,DXGK_DISPLAY_INFORMATION* info){
 if(info)RtlZeroMemory(info,sizeof(*info));
 // VirtIO-GPU has no linear physical POST framebuffer to hand back to BasicDisplay;
 // returning STATUS_NOT_SUPPORTED tells dxgkrnl to fall back cleanly to DxgkDdiStopDevice.
 return STATUS_NOT_SUPPORTED;
}
static NTSTATUS SysDisplayEnable(PVOID,D3DDDI_VIDEO_PRESENT_TARGET_ID,PDXGKARG_SYSTEM_DISPLAY_ENABLE_FLAGS,UINT*,UINT*,D3DDDIFORMAT*){
 return STATUS_UNSUCCESSFUL;
}
static VOID SysDisplayWrite(PVOID,PVOID,UINT,UINT,UINT,UINT,UINT){}
// Aggregate system-memory mapping window. VidMm caps its resident bytes
// against guest RAM. This neither reserves BAR4 nor changes per-BO limits.
static constexpr u64 kSystemApertureBytes=1ull<<30;
static NTSTATUS Query(HANDLE ctx,const DXGKARG_QUERYADAPTERINFO* q){
 auto a=(Adapter*)ctx;
 if(!q||(!q->pOutputData&&q->OutputDataSize))return STATUS_INVALID_PARAMETER;
 TraceReg(L"TraceQaiLast",(ULONG)q->Type);
 switch(q->Type){
 case DXGKQAITYPE_UMDRIVERPRIVATE:
  if(q->pOutputData&&q->OutputDataSize)RtlZeroMemory(q->pOutputData,q->OutputDataSize);
  return STATUS_SUCCESS;
 case DXGKQAITYPE_DRIVERCAPS:
  if(!q->pOutputData||q->OutputDataSize<offsetof(DXGK_DRIVERCAPS,SupportNonVGA)+sizeof(BOOLEAN))return STATUS_BUFFER_TOO_SMALL;
  {
   auto c=(DXGK_DRIVERCAPS*)q->pOutputData;
   RtlZeroMemory(c,q->OutputDataSize);
   c->WDDMVersion=DXGKDDI_WDDMv2_2;
   c->HighestAcceptableAddress.QuadPart=MAXLONGLONG;
   c->PreemptionCaps.GraphicsPreemptionGranularity=D3DKMDT_GRAPHICS_PREEMPTION_NONE;
   c->PreemptionCaps.ComputePreemptionGranularity=D3DKMDT_COMPUTE_PREEMPTION_NONE;
   if(a->cursorEnabled){
    c->MaxPointerWidth=c->MaxPointerHeight=cursorEdge;
    c->PointerCaps.Color=1;
   }
   c->FlipCaps.FlipOnVSyncMmIo=TRUE;
   c->MaxQueuedFlipOnVSync=1;
   c->MemoryManagementCaps.VirtualAddressingSupported=1;
   c->MemoryManagementCaps.GpuMmuSupported=1;
   c->MemoryManagementCaps.SectionBackedPrimary=TRUE;
   c->SchedulingCaps.MultiEngineAware=1;
   c->SchedulingCaps.PreemptionAware=1;
   c->GpuEngineTopology.NbAsymetricProcessingNodes=1;
   c->SupportNonVGA=TRUE;
   TraceReg(L"TraceStage",41);
   return STATUS_SUCCESS;
  }
 case DXGKQAITYPE_QUERYSEGMENT3:
  if(q->OutputDataSize<sizeof(DXGK_QUERYSEGMENTOUT3))return STATUS_BUFFER_TOO_SMALL;
  {
   auto o=(DXGK_QUERYSEGMENTOUT3*)q->pOutputData;
   const UINT count=ArenaBytes(a)?2:1;
   if(!o->pSegmentDescriptor||!o->NbSegment){o->NbSegment=count;return STATUS_SUCCESS;}
   if(o->NbSegment<count)return STATUS_BUFFER_TOO_SMALL;
   auto& s=o->pSegmentDescriptor[0];s={};
   s.Flags.Aperture=1;s.Size=s.CommitLimit=kSystemApertureBytes;
   if(count==2){
    auto& linear=o->pSegmentDescriptor[1];linear={};
    linear.Flags.CpuVisible=1;
    linear.CpuTranslatedAddress.QuadPart=a->bars[2].pa.QuadPart+kArenaBase;
    linear.Size=linear.CommitLimit=ArenaBytes(a);
   }
   o->NbSegment=count;
   o->PagingBufferSegmentId=0;o->PagingBufferSize=10*PAGE_SIZE;o->PagingBufferPrivateDataSize=64;
   return STATUS_SUCCESS;
  }
 case DXGKQAITYPE_QUERYSEGMENT4:
  if(q->OutputDataSize<sizeof(DXGK_QUERYSEGMENTOUT4))return STATUS_BUFFER_TOO_SMALL;
  {
   auto o=(DXGK_QUERYSEGMENTOUT4*)q->pOutputData;
   const UINT count=ArenaBytes(a)?2:1;
   if(!o->pSegmentDescriptor||!o->NbSegment){o->NbSegment=count;return STATUS_SUCCESS;}
   if(o->NbSegment<count)return STATUS_BUFFER_TOO_SMALL;
   if(o->SegmentDescriptorStride<sizeof(DXGK_SEGMENTDESCRIPTOR4))return STATUS_INVALID_PARAMETER;
   RtlZeroMemory(o->pSegmentDescriptor,o->SegmentDescriptorStride);
   auto& s=*(DXGK_SEGMENTDESCRIPTOR4*)o->pSegmentDescriptor;
   s.Flags.Aperture=1;s.Size=s.CommitLimit=kSystemApertureBytes;
   if(count==2){
    auto& linear=*(DXGK_SEGMENTDESCRIPTOR4*)((PUCHAR)o->pSegmentDescriptor+o->SegmentDescriptorStride);linear={};
    linear.Flags.CpuVisible=1;
    linear.CpuTranslatedAddress.QuadPart=a->bars[2].pa.QuadPart+kArenaBase;
    linear.Size=linear.CommitLimit=ArenaBytes(a);
   }
   o->NbSegment=count;
   o->PagingBufferSegmentId=0;o->PagingBufferSize=10*PAGE_SIZE;o->PagingBufferPrivateDataSize=64;
   return STATUS_SUCCESS;
  }
 case DXGKQAITYPE_DISPLAY_DRIVERCAPS_EXTENSION:
  if(!q->pOutputData||!q->OutputDataSize)return STATUS_BUFFER_TOO_SMALL;
  RtlZeroMemory(q->pOutputData,q->OutputDataSize);
  return STATUS_SUCCESS;
 case DXGKQAITYPE_PHYSICALADAPTERCAPS:
  if(!q->pOutputData||q->OutputDataSize<offsetof(DXGK_PHYSICALADAPTERCAPS,DxgkPhysicalAdapterHandle)+sizeof(HANDLE))return STATUS_BUFFER_TOO_SMALL;
  {
   auto c=(DXGK_PHYSICALADAPTERCAPS*)q->pOutputData;
   RtlZeroMemory(c,q->OutputDataSize);
   c->NumExecutionNodes=1;c->PagingNodeIndex=0;c->DxgkPhysicalAdapterHandle=a->dx.DeviceHandle;
   return STATUS_SUCCESS;
  }
 case DXGKQAITYPE_HISTORYBUFFERPRECISION:
  if(q->OutputDataSize<sizeof(DXGKARG_HISTORYBUFFERPRECISION))return STATUS_BUFFER_TOO_SMALL;
  ((DXGKARG_HISTORYBUFFERPRECISION*)q->pOutputData)->PrecisionBits=64;
  return STATUS_SUCCESS;
 case DXGKQAITYPE_WDDMDEVICECAPS:
  if(q->OutputDataSize<sizeof(DXGK_WDDMDEVICECAPS))return STATUS_BUFFER_TOO_SMALL;
  {
   auto c=(DXGK_WDDMDEVICECAPS*)q->pOutputData;*c={};
   c->WDDMVersion=DXGKDDI_WDDMv2_2;
   return STATUS_SUCCESS;
  }
 case DXGKQAITYPE_64BITONLYCAPS:
  if(q->pOutputData&&q->OutputDataSize)RtlZeroMemory(q->pOutputData,q->OutputDataSize);
  return STATUS_SUCCESS;
 case DXGKQAITYPE_GPUMMUCAPS:
  if(q->OutputDataSize<sizeof(DXGK_GPUMMUCAPS))return STATUS_BUFFER_TOO_SMALL;
  {
   auto c=(DXGK_GPUMMUCAPS*)q->pOutputData;*c={};
   c->ExplicitPageTableInvalidation=1;
   c->CacheCoherentMemorySupported=1;
   c->ZeroInPteSupported=1;
   c->PageTableUpdateMode=DXGK_PAGETABLEUPDATE_CPU_VIRTUAL;
   c->VirtualAddressBitCount=48;
   c->PageTableLevelCount=4;
   return STATUS_SUCCESS;
  }
 case DXGKQAITYPE_PAGETABLELEVELDESC:
  if(!q->pInputData)return STATUS_INVALID_PARAMETER;
  if(q->InputDataSize<sizeof(DXGK_QUERYPAGETABLELEVELDESCIN)||q->OutputDataSize<sizeof(DXGK_PAGE_TABLE_LEVEL_DESC))return STATUS_BUFFER_TOO_SMALL;
  {
   auto in=(const DXGK_QUERYPAGETABLELEVELDESCIN*)q->pInputData;
   if(in->LevelIndex>=4)return STATUS_INVALID_PARAMETER;
   auto d=(DXGK_PAGE_TABLE_LEVEL_DESC*)q->pOutputData;*d={};
   d->PageTableIndexBitCount=9;
   d->PageTableSegmentId=0;
   d->PagingProcessPageTableSegmentId=0;
   d->PageTableSizeInBytes=PAGE_SIZE;
   d->PageTableAlignmentInBytes=PAGE_SIZE;
   return STATUS_SUCCESS;
  }
 default:
  TraceReg(L"TraceQaiUnsup",(ULONG)q->Type);
  return STATUS_NOT_SUPPORTED;
 }
}
static NTSTATUS GetNodeMeta(HANDLE,UINT idx,DXGK_NODEMETADATA* meta){
 if(idx!=0||!meta)return STATUS_INVALID_PARAMETER;
 *meta={};
 meta->EngineType=DXGK_ENGINE_TYPE_3D;
 RtlCopyMemory(meta->FriendlyName,L"3D",sizeof(L"3D"));
 TraceReg(L"TraceStage",5);
 return STATUS_SUCCESS;
}
static NTSTATUS CreateProc(HANDLE,DXGKARG_CREATEPROCESS* p){
 if(!p)return STATUS_INVALID_PARAMETER;
 auto proc=(VkbProcess*)ExAllocatePool2(POOL_FLAG_NON_PAGED,sizeof(VkbProcess),'pBkV');
 if(!proc)return STATUS_INSUFFICIENT_RESOURCES;
 proc->pid=PsGetCurrentProcessId();p->hKmdProcess=proc;
 return STATUS_SUCCESS;
}
static NTSTATUS DestroyProc(HANDLE,HANDLE h){if(h)ExFreePool(h);return STATUS_SUCCESS;}
// Called under the transport mutex. Never dereference an unverified escape handle.
VkbDevice* FindDevice(Adapter*a,HANDLE handle,u32 id){
 for(auto l=a->devices.Flink;l!=&a->devices;l=l->Flink){
  auto d=CONTAINING_RECORD(l,VkbDevice,link);
  if(!d->closing&&d->ownerPid==PsGetCurrentProcessId()&&
     (handle?d->token==handle:(id>=2&&d->ctxReady&&d->ctxId==id)))return d;
 }
 return nullptr;
}
void DropDevice(VkbDevice*d){
 if(--d->refCount)return;
 KIRQL old;
 KeAcquireSpinLock(&registryLock,&old);
 RemoveEntryList(&d->registry);
 KeReleaseSpinLock(&registryLock,old);
 ReleaseHost(d);RemoveEntryList(&d->link);d->magic=0;ExFreePool(d);
}
static NTSTATUS CreateDev(HANDLE ctx,DXGKARG_CREATEDEVICE*p){
 if(KeGetCurrentIrql()>APC_LEVEL)return STATUS_INVALID_DEVICE_STATE;
 if(!p)return STATUS_INVALID_PARAMETER;
 AdapterPin lifetime((Adapter*)ctx);if(!lifetime.a)return STATUS_DELETE_PENDING;
 auto d=(VkbDevice*)ExAllocatePool2(POOL_FLAG_NON_PAGED,sizeof(VkbDevice),'dBkV');
 if(!d)return STATUS_INSUFFICIENT_RESOURCES;
 d->token=NewToken();
 d->a=(Adapter*)ctx;d->refCount=1;d->magic=kDeviceMagic;
 d->ownerPid=p->hKmdProcess?((VkbProcess*)p->hKmdProcess)->pid:PsGetCurrentProcessId();
 InitializeListHead(&d->opens);
 DeviceLock guard(d->a);
 InsertTailList(&d->a->devices,&d->link);
 KIRQL old;
 KeAcquireSpinLock(&registryLock,&old);
 InsertTailList(&registry,&d->registry);
 KeReleaseSpinLock(&registryLock,old);
 p->hDevice=d->token;return STATUS_SUCCESS;
}
static NTSTATUS DestroyDev(HANDLE h){
 if(KeGetCurrentIrql()>APC_LEVEL)return STATUS_INVALID_DEVICE_STATE;
 DevicePin pin(h);
 if(!pin.a)return STATUS_INVALID_HANDLE;
 DeviceLock guard(pin.a);
 auto d=pin.resolve(h);
 if(!d)return STATUS_INVALID_HANDLE;
 d->closing=true;CloseOpens(d);DropDevice(d);return STATUS_SUCCESS;
}
static NTSTATUS CreateCtx(HANDLE ctx,DXGKARG_CREATECONTEXT* p){
 if(!p)return STATUS_INVALID_PARAMETER;
 HANDLE h=ctx;
 if(KeGetCurrentIrql()>APC_LEVEL)return STATUS_INVALID_DEVICE_STATE;
 DevicePin pin(h);
 if(!pin.a)return STATUS_INVALID_HANDLE;
 DeviceLock guard(pin.a);
 auto d=pin.resolve(h);
 if(!d)return STATUS_INVALID_HANDLE;
 p->hContext=d->a;
 p->ContextInfo={};
 p->ContextInfo.DmaBufferSize=4096;
 p->ContextInfo.DmaBufferSegmentSet=0;
 p->ContextInfo.DmaBufferPrivateDataSize=64;
 p->ContextInfo.AllocationListSize=16;
 p->ContextInfo.PatchLocationListSize=0;
 p->ContextInfo.Caps.NoPatchingRequired=1;
 TraceReg(L"TraceStage",8);
 return STATUS_SUCCESS;
}
static NTSTATUS DestroyCtx(HANDLE){return STATUS_SUCCESS;}
static DXGKDDI_CALIBRATEGPUCLOCK CalibrateGpuClock;
_Use_decl_annotations_
static NTSTATUS APIENTRY CalibrateGpuClock(HANDLE h,UINT32,UINT32,DXGKARG_CALIBRATEGPUCLOCK* clock){
 if(!h||!clock)return STATUS_INVALID_PARAMETER;
 LARGE_INTEGER freq{};
 const auto qpc=KeQueryPerformanceCounter(&freq);
 clock->GpuFrequency=static_cast<UINT64>(freq.QuadPart);
 clock->GpuClockCounter=static_cast<UINT64>(qpc.QuadPart);
 clock->CpuClockCounter=clock->GpuClockCounter;
 return STATUS_SUCCESS;
}
static DXGKDDI_QUERYENGINESTATUS QueryEngineStatus;
_Use_decl_annotations_
static NTSTATUS APIENTRY QueryEngineStatus(HANDLE h,DXGKARG_QUERYENGINESTATUS* p){
 if(!h||!p)return STATUS_INVALID_PARAMETER;
 const auto* a=static_cast<Adapter*>(h);
 p->EngineStatus.Value=0;
 p->EngineStatus.Responsive=(!a->fault&&a->online)?1u:0u;
 return STATUS_SUCCESS;
}
static DXGKDDI_COLLECTDBGINFO CollectDbgInfo;
_Use_decl_annotations_
static NTSTATUS APIENTRY CollectDbgInfo(HANDLE h,const DXGKARG_COLLECTDBGINFO* p){
 if(!h||!p||(!p->pBuffer&&p->BufferSize))return STATUS_INVALID_PARAMETER;
 if(!p->BufferSize)return STATUS_SUCCESS;
 // TDR can interrupt a stalled transfer. Never wait for DeviceLock or touch an allocation.
 const auto* a=static_cast<Adapter*>(h);
 RtlZeroMemory(p->pBuffer,p->BufferSize);
 const SIZE_T capacity=p->BufferSize<192?p->BufferSize:192;
 const auto status=RtlStringCbPrintfA(static_cast<char*>(p->pBuffer),capacity,
  "online=%ld fault=%ld subFence=%u doneFence=%u activePrimary=%u scanoutRes=%u lastBindFail=%ld",
  ReadNoFence(&a->online),ReadNoFence(&a->fault),
  static_cast<UINT>(ReadNoFence(&a->lastSubmittedFence)),static_cast<UINT>(ReadNoFence(&a->lastCompletedFence)),
  ReadUInt32NoFence(&a->info.activePrimaryResId),ReadUInt32NoFence(&a->info.scanoutResId),ReadNoFence(&a->lastBindFail));
 // ntstrsafe also terminates truncated output, including a one-byte buffer.
 return status==STATUS_BUFFER_OVERFLOW?STATUS_SUCCESS:status;
}
static NTSTATUS QueryFence(HANDLE ctx,DXGKARG_QUERYCURRENTFENCE* fence){
 if(!ctx||!fence)return STATUS_INVALID_PARAMETER;
 fence->CurrentFence=(UINT)InterlockedCompareExchange(&((Adapter*)ctx)->lastCompletedFence,0,0);
 return STATUS_SUCCESS;
}
struct DmaNotifyCtx {
 Adapter* a;
 UINT fenceId,node,engine,lastCompleted;
 bool preempt;
};
static KSYNCHRONIZE_ROUTINE NotifyDmaRoutine;
_Use_decl_annotations_
static BOOLEAN NotifyDmaRoutine(PVOID param){
 if(!param)return FALSE;
 auto* n=static_cast<DmaNotifyCtx*>(param);
 DXGKARGCB_NOTIFY_INTERRUPT_DATA d{};
 if(n->preempt){
  d.InterruptType=DXGK_INTERRUPT_DMA_PREEMPTED;
  d.DmaPreempted.PreemptionFenceId=n->fenceId;
  d.DmaPreempted.NodeOrdinal=n->node;
  d.DmaPreempted.EngineOrdinal=n->engine;
  d.DmaPreempted.LastCompletedFenceId=n->lastCompleted;
 }else{
  InterlockedExchange(&n->a->lastCompletedFence,static_cast<LONG>(n->fenceId));
  d.InterruptType=DXGK_INTERRUPT_DMA_COMPLETED;
  d.DmaCompleted.SubmissionFenceId=n->fenceId;
  d.DmaCompleted.NodeOrdinal=n->node;
  d.DmaCompleted.EngineOrdinal=n->engine;
 }
 n->a->dx.DxgkCbNotifyInterrupt(n->a->dx.DeviceHandle,&d);
 n->a->dx.DxgkCbQueueDpc(n->a->dx.DeviceHandle);
 return TRUE;
}
static NTSTATUS CompleteWddmFence(Adapter* a,UINT fenceId,UINT node,UINT engine,bool preempt,UINT lastCompleted){
 DmaNotifyCtx n{a,fenceId,node,engine,lastCompleted,preempt};
 BOOLEAN ret=FALSE;
 auto s=a->dx.DxgkCbSynchronizeExecution(a->dx.DeviceHandle,NotifyDmaRoutine,&n,0,&ret);
 return NT_SUCCESS(s)&&!ret?STATUS_IO_DEVICE_ERROR:s;
}
static NTSTATUS QueueWddmFence(Adapter* a,UINT fenceId,UINT node,UINT engine,bool preempt){
 if(node||engine)return STATUS_INVALID_PARAMETER;
 KIRQL old;
 KeAcquireSpinLock(&a->fenceLock,&old);
 if(!a->online||a->fault||a->fences.resetting){
  KeReleaseSpinLock(&a->fenceLock,old);
  return STATUS_DEVICE_NOT_READY;
 }
 if(!a->fences.push({fenceId,node,engine,preempt})){
  KeReleaseSpinLock(&a->fenceLock,old);
  return STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER;
 }
 if(!preempt){
  // Publish accepted submissions in queue order before the DPC can dequeue.
  InterlockedExchange(&a->lastSubmittedFence,static_cast<LONG>(fenceId));
 }
 if(!a->fences.draining)KeInsertQueueDpc(&a->fenceDpc,nullptr,nullptr);
 KeReleaseSpinLock(&a->fenceLock,old);
 return STATUS_SUCCESS;
}
_Use_decl_annotations_
static VOID FenceDpcRoutine(PKDPC,PVOID ctx,PVOID,PVOID){
 if(!ctx)return;
 auto* a=static_cast<Adapter*>(ctx);
 KeAcquireSpinLockAtDpcLevel(&a->fenceLock);
 if(!a->fences.start()){
  KeReleaseSpinLockFromDpcLevel(&a->fenceLock);
  return;
 }
 KeClearEvent(&a->fenceIdle);
 PendingFence item{};
 while(a->fences.take(item)){
  KeReleaseSpinLockFromDpcLevel(&a->fenceLock);
  if(a->online&&!a->fault){
   const UINT done=static_cast<UINT>(ReadNoFence(&a->lastCompletedFence));
   if(!NT_SUCCESS(CompleteWddmFence(a,item.fenceId,item.node,item.engine,item.preempt,done)))
    InterlockedExchange(&a->fault,1);
  }
  KeAcquireSpinLockAtDpcLevel(&a->fenceLock);
 }
 KeSetEvent(&a->fenceIdle,IO_NO_INCREMENT,FALSE);
 KeReleaseSpinLockFromDpcLevel(&a->fenceLock);
}
static NTSTATUS BuildPaging(HANDLE ctx,DXGKARG_BUILDPAGINGBUFFER* p){
 if(!p)return STATUS_INVALID_PARAMETER;
 if(p->Operation==DXGK_OPERATION_NOTIFY_RESIDENCY)return Residency((Adapter*)ctx,p);
 return STATUS_SUCCESS;
}
static NTSTATUS SubmitCmd(HANDLE ctx,const DXGKARG_SUBMITCOMMAND* p){
 if(!ctx||!p)return STATUS_INVALID_PARAMETER;
 return QueueWddmFence((Adapter*)ctx,p->SubmissionFenceId,p->NodeOrdinal,p->EngineOrdinal,false);
}
static NTSTATUS SubmitCmdVirtual(HANDLE ctx,const DXGKARG_SUBMITCOMMANDVIRTUAL* p){
 if(!ctx||!p)return STATUS_INVALID_PARAMETER;
 return QueueWddmFence((Adapter*)ctx,p->SubmissionFenceId,p->NodeOrdinal,p->EngineOrdinal,false);
}
static DXGKDDI_PREEMPTCOMMAND PreemptCommand;
_Use_decl_annotations_
static NTSTATUS APIENTRY PreemptCommand(HANDLE h,const DXGKARG_PREEMPTCOMMAND* p){
 if(!h||!p||p->NodeOrdinal!=0||p->EngineOrdinal!=0)return STATUS_INVALID_PARAMETER;
 return QueueWddmFence(static_cast<Adapter*>(h),p->PreemptionFenceId,p->NodeOrdinal,p->EngineOrdinal,true);
}
static DXGKDDI_CANCELCOMMAND CancelCommand;
_Use_decl_annotations_
static NTSTATUS APIENTRY CancelCommand(HANDLE h,const DXGKARG_CANCELCOMMAND* p){
 if(!h||!p)return STATUS_INVALID_PARAMETER;
 return STATUS_SUCCESS;
}
static DXGKDDI_RESETENGINE ResetEngine;
_Use_decl_annotations_
static NTSTATUS APIENTRY ResetEngine(HANDLE h,DXGKARG_RESETENGINE* p){
 if(!h||!p||p->NodeOrdinal!=0||p->EngineOrdinal!=0)return STATUS_INVALID_PARAMETER;
 auto* a=static_cast<Adapter*>(h);
 KIRQL old;
 KeAcquireSpinLock(&a->fenceLock,&old);
 if(a->fences.resetting){
  KeReleaseSpinLock(&a->fenceLock,old);
  return STATUS_DEVICE_BUSY;
 }
 a->fences.resetting=true;
 KeReleaseSpinLock(&a->fenceLock,old);
 // Let the current synchronized notification finish before discarding the tail.
 LARGE_INTEGER timeout{};
 timeout.QuadPart=-10000000LL;
 if(KeWaitForSingleObject(&a->fenceIdle,Executive,KernelMode,FALSE,&timeout)!=STATUS_SUCCESS){
  InterlockedExchange(&a->fault,1);
  return STATUS_IO_TIMEOUT;
 }
 KeAcquireSpinLock(&a->fenceLock,&old);
 const LONG submitted=ReadNoFence(&a->lastSubmittedFence);
 const LONG completed=ReadNoFence(&a->lastCompletedFence);
 p->LastAbortedFenceId=submitted!=completed?static_cast<UINT>(submitted):0u;
 InterlockedExchange(&a->lastSubmittedFence,completed);
 a->fences.clear();
 KeReleaseSpinLock(&a->fenceLock,old);
 if(!ReadNoFence(&a->online)||ReadNoFence(&a->fault))return STATUS_DEVICE_NOT_READY;
 return STATUS_SUCCESS;
}
static DXGKDDI_QUERYDEPENDENTENGINEGROUP QueryDependentEngineGroup;
_Use_decl_annotations_
static NTSTATUS APIENTRY QueryDependentEngineGroup(HANDLE h,DXGKARG_QUERYDEPENDENTENGINEGROUP* p){
 if(!h||!p||p->NodeOrdinal!=0||p->EngineOrdinal!=0)return STATUS_INVALID_PARAMETER;
 p->DependentNodeOrdinalMask=1u;
 return STATUS_SUCCESS;
}
static DXGKDDI_RESETFROMTIMEOUT ResetFromTimeout;
_Use_decl_annotations_
static NTSTATUS APIENTRY ResetFromTimeout(HANDLE h){
 if(!h)return STATUS_INVALID_PARAMETER;
 InterlockedExchange(&static_cast<Adapter*>(h)->fault,1);
 return Stop(h);
}
static DXGKDDI_RESTARTFROMTIMEOUT RestartFromTimeout;
_Use_decl_annotations_
static NTSTATUS APIENTRY RestartFromTimeout(HANDLE h){
 if(!h)return STATUS_INVALID_PARAMETER;
 return Restart(h);
}
static VOID APIENTRY ResetDevice(PVOID h){
 if(!h)return;
 InterlockedExchange(&static_cast<Adapter*>(h)->fault,1);
}
static VOID SetRootPt(HANDLE,const DXGKARG_SETROOTPAGETABLE*){}
static SIZE_T GetRootPtSize(HANDLE,DXGKARG_GETROOTPAGETABLESIZE* p){
 SIZE_T bytes=((SIZE_T)p->NumberOfPte*8+PAGE_SIZE-1)&~(SIZE_T)(PAGE_SIZE-1);
 if(!bytes)bytes=PAGE_SIZE;
 p->NumberOfPte=(UINT)(bytes/8);
 return bytes;
}
void InstallAdapter(DRIVER_INITIALIZATION_DATA& d){
 KeInitializeSpinLock(&registryLock);
 d.DxgkDdiAddDevice=Add;d.DxgkDdiStartDevice=Start;d.DxgkDdiStopDevice=Stop;
 d.DxgkDdiStopDeviceAndReleasePostDisplayOwnership=StopAndRelease;
 d.DxgkDdiSystemDisplayEnable=SysDisplayEnable;d.DxgkDdiSystemDisplayWrite=SysDisplayWrite;
 d.DxgkDdiRemoveDevice=Remove;d.DxgkDdiSetPowerState=Power;d.DxgkDdiQueryAdapterInfo=Query;
 d.DxgkDdiGetNodeMetadata=GetNodeMeta;
 d.DxgkDdiCreateProcess=CreateProc;d.DxgkDdiDestroyProcess=DestroyProc;
 d.DxgkDdiCreateDevice=CreateDev;d.DxgkDdiDestroyDevice=DestroyDev;
 d.DxgkDdiCreateContext=CreateCtx;d.DxgkDdiDestroyContext=DestroyCtx;
 d.DxgkDdiBuildPagingBuffer=BuildPaging;
 d.DxgkDdiSubmitCommand=SubmitCmd;
 d.DxgkDdiSubmitCommandVirtual=SubmitCmdVirtual;
 d.DxgkDdiPreemptCommand=PreemptCommand;
 d.DxgkDdiCancelCommand=CancelCommand;
 d.DxgkDdiResetEngine=ResetEngine;
 d.DxgkDdiQueryDependentEngineGroup=QueryDependentEngineGroup;
 d.DxgkDdiQueryCurrentFence=QueryFence;
 d.DxgkDdiCalibrateGpuClock=CalibrateGpuClock;
 d.DxgkDdiQueryEngineStatus=QueryEngineStatus;
 d.DxgkDdiCollectDbgInfo=CollectDbgInfo;
 d.DxgkDdiSetRootPageTable=SetRootPt;
 d.DxgkDdiGetRootPageTableSize=GetRootPtSize;
 d.DxgkDdiResetFromTimeout=ResetFromTimeout;
 d.DxgkDdiRestartFromTimeout=RestartFromTimeout;
 d.DxgkDdiResetDevice=ResetDevice;
 d.DxgkDdiUnload=[](){};
}
