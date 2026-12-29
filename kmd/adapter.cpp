#include "vkb.h"
static volatile LONG gDebugTrace=0;
void InitDebugTrace(){
 ULONG val=0,def=0;
 RTL_QUERY_REGISTRY_TABLE tbl[2]={};
 tbl[0].Flags=RTL_QUERY_REGISTRY_DIRECT|RTL_QUERY_REGISTRY_TYPECHECK;
 tbl[0].Name=L"DebugTrace";
 tbl[0].EntryContext=&val;
 tbl[0].DefaultType=(REG_DWORD<<RTL_QUERY_REGISTRY_TYPECHECK_SHIFT)|REG_DWORD;
 tbl[0].DefaultData=&def;
 tbl[0].DefaultLength=sizeof(def);
 if(NT_SUCCESS(RtlQueryRegistryValues(RTL_REGISTRY_SERVICES,L"vkbase\\Parameters",tbl,nullptr,nullptr))&&val){
  InterlockedExchange(&gDebugTrace,1);
 }
}
void TraceReg(PCWSTR name, ULONG value){
 if(InterlockedCompareExchange(&gDebugTrace,0,0)&&KeGetCurrentIrql()==PASSIVE_LEVEL){
  RtlWriteRegistryValue(RTL_REGISTRY_SERVICES,L"vkbase\\Parameters",name,REG_DWORD,&value,sizeof(value));
 }
}
static NTSTATUS Add(PDEVICE_OBJECT p, PVOID* out){
 TraceReg(L"TraceStage",1);
 auto a=(Adapter*)ExAllocatePool2(POOL_FLAG_NON_PAGED,sizeof(Adapter),'abkV');
 if(!a)return STATUS_INSUFFICIENT_RESOURCES;
 KeInitializeMutex(&a->lock,0);a->pdo=p;a->nextResId=16;*out=a;return STATUS_SUCCESS;
}
static NTSTATUS Restart(PVOID ctx){
 auto a=(Adapter*)ctx;
 a->fault=0;a->prefix=a->issued=a->seq=0;a->nextResId=16;
 TraceReg(L"TraceStage",2);
 auto s=Pci(a);
 TraceReg(L"TracePci",(ULONG)s);
 if(NT_SUCCESS(s)){
  TraceReg(L"TraceStage",3);
  s=Init(a);
  TraceReg(L"TraceInit",(ULONG)s);
 }
 if(NT_SUCCESS(s))s=StartWorker(a);
 if(!NT_SUCCESS(s)){StopWorker(a);Shutdown(a);}
 else{
  InterlockedExchange(&a->online,1);
  TraceReg(L"TraceStage",4);
  TraceReg(L"TraceGpuId",a->info.gpu);
 }
 return s;
}
static NTSTATUS Start(PVOID ctx,DXGK_START_INFO*,DXGKRNL_INTERFACE* dx,ULONG* v,ULONG* c){
 auto a=(Adapter*)ctx;a->dx=*dx;
 *v=*c=1;return Restart(ctx);
}
static NTSTATUS Stop(PVOID ctx){
 auto a=(Adapter*)ctx;
 TraceReg(L"TraceStop",1);
 StopWorker(a);
 KeWaitForSingleObject(&a->lock,Executive,KernelMode,FALSE,nullptr);
 Shutdown(a);KeReleaseMutex(&a->lock,FALSE);return STATUS_SUCCESS;
}
static NTSTATUS Remove(PVOID ctx){ExFreePool(ctx);return STATUS_SUCCESS;}
static NTSTATUS Power(PVOID ctx,ULONG uid,DEVICE_POWER_STATE state,POWER_ACTION){
 if(uid!=DISPLAY_ADAPTER_HW_ID)return STATUS_SUCCESS;
 auto a=(Adapter*)ctx;
 if(state==PowerDeviceD0)return a->online?STATUS_SUCCESS:Restart(ctx);
 return Stop(ctx);
}
static NTSTATUS StopAndRelease(PVOID ctx,D3DDDI_VIDEO_PRESENT_TARGET_ID,DXGK_DISPLAY_INFORMATION* info){
 if(info)RtlZeroMemory(info,sizeof(*info));
 return Stop(ctx);
}
static NTSTATUS SysDisplayEnable(PVOID,D3DDDI_VIDEO_PRESENT_TARGET_ID,PDXGKARG_SYSTEM_DISPLAY_ENABLE_FLAGS,UINT*,UINT*,D3DDDIFORMAT*){
 return STATUS_UNSUCCESSFUL;
}
static VOID SysDisplayWrite(PVOID,PVOID,UINT,UINT,UINT,UINT,UINT){}
static NTSTATUS Query(HANDLE ctx,const DXGKARG_QUERYADAPTERINFO* q){
 auto a=(Adapter*)ctx;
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
   if(!o->pSegmentDescriptor||o->NbSegment==0){o->NbSegment=1;return STATUS_SUCCESS;}
   auto& s=o->pSegmentDescriptor[0];s={};
   s.Flags.Aperture=1;s.Size=64u<<20;s.CommitLimit=64u<<20;
   o->NbSegment=1;
   o->PagingBufferSegmentId=0;o->PagingBufferSize=10*PAGE_SIZE;o->PagingBufferPrivateDataSize=64;
   return STATUS_SUCCESS;
  }
 case DXGKQAITYPE_QUERYSEGMENT4:
  if(q->OutputDataSize<sizeof(DXGK_QUERYSEGMENTOUT4))return STATUS_BUFFER_TOO_SMALL;
  {
   auto o=(DXGK_QUERYSEGMENTOUT4*)q->pOutputData;
   if(!o->pSegmentDescriptor||o->NbSegment==0){o->NbSegment=1;return STATUS_SUCCESS;}
   if(o->SegmentDescriptorStride<sizeof(DXGK_SEGMENTDESCRIPTOR4))return STATUS_INVALID_PARAMETER;
   RtlZeroMemory(o->pSegmentDescriptor,o->SegmentDescriptorStride);
   auto& s=*(DXGK_SEGMENTDESCRIPTOR4*)o->pSegmentDescriptor;
   s.Flags.Aperture=1;s.Size=64u<<20;s.CommitLimit=64u<<20;
   o->NbSegment=1;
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
 p->hKmdProcess=(HANDLE)0x50524F43ULL;
 TraceReg(L"TraceStage",6);
 return STATUS_SUCCESS;
}
static NTSTATUS DestroyProc(HANDLE,HANDLE){return STATUS_SUCCESS;}
static NTSTATUS CreateDev(HANDLE ctx,DXGKARG_CREATEDEVICE* p){
 if(!p)return STATUS_INVALID_PARAMETER;
 p->hDevice=ctx;
 TraceReg(L"TraceStage",7);
 return STATUS_SUCCESS;
}
static NTSTATUS DestroyDev(HANDLE){return STATUS_SUCCESS;}
static NTSTATUS CreateCtx(HANDLE ctx,DXGKARG_CREATECONTEXT* p){
 if(!p)return STATUS_INVALID_PARAMETER;
 p->hContext=ctx;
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
static NTSTATUS QueryFence(HANDLE ctx,DXGKARG_QUERYCURRENTFENCE* fence){
 if(!fence)return STATUS_INVALID_PARAMETER;
 fence->CurrentFence=(UINT)InterlockedCompareExchange(&((Adapter*)ctx)->wddmFence,0,0);
 return STATUS_SUCCESS;
}
struct DmaNotifyCtx {
 Adapter* a;
 UINT fenceId,node,engine;
};
static BOOLEAN NotifyDmaRoutine(PVOID param){
 auto* n=(DmaNotifyCtx*)param;
 DXGKARGCB_NOTIFY_INTERRUPT_DATA d{};
 d.InterruptType=DXGK_INTERRUPT_DMA_COMPLETED;
 d.DmaCompleted.SubmissionFenceId=n->fenceId;
 d.DmaCompleted.NodeOrdinal=n->node;
 d.DmaCompleted.EngineOrdinal=n->engine;
 n->a->dx.DxgkCbNotifyInterrupt(n->a->dx.DeviceHandle,&d);
 n->a->dx.DxgkCbQueueDpc(n->a->dx.DeviceHandle);
 return TRUE;
}
static NTSTATUS CompleteWddmFence(Adapter* a,UINT fenceId,UINT node,UINT engine){
 InterlockedExchange(&a->wddmFence,(LONG)fenceId);
 DmaNotifyCtx n{a,fenceId,node,engine};
 BOOLEAN ret=FALSE;
 return a->dx.DxgkCbSynchronizeExecution(a->dx.DeviceHandle,NotifyDmaRoutine,&n,0,&ret);
}
static NTSTATUS BuildPaging(HANDLE,DXGKARG_BUILDPAGINGBUFFER* p){
 if(!p)return STATUS_INVALID_PARAMETER;
 return STATUS_SUCCESS;
}
static NTSTATUS SubmitCmd(HANDLE ctx,const DXGKARG_SUBMITCOMMAND* p){
 if(!p)return STATUS_INVALID_PARAMETER;
 return CompleteWddmFence((Adapter*)ctx,p->SubmissionFenceId,p->NodeOrdinal,p->EngineOrdinal);
}
static NTSTATUS SubmitCmdVirtual(HANDLE ctx,const DXGKARG_SUBMITCOMMANDVIRTUAL* p){
 if(!p)return STATUS_INVALID_PARAMETER;
 return CompleteWddmFence((Adapter*)ctx,p->SubmissionFenceId,p->NodeOrdinal,p->EngineOrdinal);
}
static VOID SetRootPt(HANDLE,const DXGKARG_SETROOTPAGETABLE*){}
static SIZE_T GetRootPtSize(HANDLE,DXGKARG_GETROOTPAGETABLESIZE* p){
 SIZE_T bytes=((SIZE_T)p->NumberOfPte*8+PAGE_SIZE-1)&~(SIZE_T)(PAGE_SIZE-1);
 if(!bytes)bytes=PAGE_SIZE;
 p->NumberOfPte=(UINT)(bytes/8);
 return bytes;
}
void InstallAdapter(DRIVER_INITIALIZATION_DATA& d){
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
 d.DxgkDdiQueryCurrentFence=QueryFence;
 d.DxgkDdiSetRootPageTable=SetRootPt;
 d.DxgkDdiGetRootPageTableSize=GetRootPtSize;
 d.DxgkDdiResetFromTimeout=[](HANDLE h)->NTSTATUS{InterlockedExchange(&((Adapter*)h)->fault,1);return Stop(h);};
 d.DxgkDdiRestartFromTimeout=Restart;
 d.DxgkDdiResetDevice=[](PVOID h){InterlockedExchange(&((Adapter*)h)->fault,1);};
 d.DxgkDdiUnload=[](){};
}
