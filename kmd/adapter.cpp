#include "vkb.h"
static NTSTATUS Add(PDEVICE_OBJECT p, PVOID* out){
 auto a=(Adapter*)ExAllocatePool2(POOL_FLAG_NON_PAGED,sizeof(Adapter),'abkV');
 if(!a)return STATUS_INSUFFICIENT_RESOURCES;
 KeInitializeMutex(&a->lock,0);a->pdo=p;*out=a;return STATUS_SUCCESS;
}
static NTSTATUS Restart(PVOID ctx){
 auto a=(Adapter*)ctx;
 a->fault=0;a->prefix=a->issued=a->seq=0;
 auto s=Pci(a);
 if(NT_SUCCESS(s))s=Init(a);
 if(!NT_SUCCESS(s))Shutdown(a);
 else InterlockedExchange(&a->online,1);
 return s;
}
static NTSTATUS Start(PVOID ctx,DXGK_START_INFO*,DXGKRNL_INTERFACE* dx,ULONG* v,ULONG* c){
 auto a=(Adapter*)ctx;a->dx=*dx;
 *v=*c=1;return Restart(ctx);
}
static NTSTATUS Stop(PVOID ctx){
 auto a=(Adapter*)ctx;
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
 switch(q->Type){
 case DXGKQAITYPE_UMDRIVERPRIVATE:
  if(q->pOutputData&&q->OutputDataSize)RtlZeroMemory(q->pOutputData,q->OutputDataSize);
  return STATUS_SUCCESS;
 case DXGKQAITYPE_DRIVERCAPS:
  if(q->OutputDataSize<sizeof(DXGK_DRIVERCAPS))return STATUS_BUFFER_TOO_SMALL;
  {
   auto c=(DXGK_DRIVERCAPS*)q->pOutputData;*c={};
   c->WDDMVersion=DXGKDDI_WDDMv2_2;
   c->GpuEngineTopology.NbAsymetricProcessingNodes=1;
   c->HighestAcceptableAddress.QuadPart=MAXLONGLONG;
   return STATUS_SUCCESS;
  }
 case DXGKQAITYPE_QUERYSEGMENT3:
  if(q->OutputDataSize<sizeof(DXGK_QUERYSEGMENTOUT3))return STATUS_BUFFER_TOO_SMALL;
  {
   auto o=(DXGK_QUERYSEGMENTOUT3*)q->pOutputData;
   if(o->pSegmentDescriptor&&o->NbSegment>=1){
    auto& s=o->pSegmentDescriptor[0];s={};
    s.Flags.Aperture=1;s.Flags.CpuVisible=1;
    s.Size=64u<<20;s.CommitLimit=64u<<20;
   }
   o->NbSegment=1;
   o->PagingBufferSegmentId=0;o->PagingBufferSize=10*PAGE_SIZE;o->PagingBufferPrivateDataSize=64;
   return STATUS_SUCCESS;
  }
 case DXGKQAITYPE_QUERYSEGMENT4:
  if(q->OutputDataSize<sizeof(DXGK_QUERYSEGMENTOUT4))return STATUS_BUFFER_TOO_SMALL;
  {
   auto o=(DXGK_QUERYSEGMENTOUT4*)q->pOutputData;
   if(o->pSegmentDescriptor&&o->NbSegment>=1){
    auto& s=*(DXGK_SEGMENTDESCRIPTOR4*)o->pSegmentDescriptor;s={};
    s.Flags.Aperture=1;s.Flags.CpuVisible=1;
    s.Size=64u<<20;s.CommitLimit=64u<<20;
   }
   o->NbSegment=1;
   o->SegmentDescriptorStride=sizeof(DXGK_SEGMENTDESCRIPTOR4);
   o->PagingBufferSegmentId=0;o->PagingBufferSize=10*PAGE_SIZE;o->PagingBufferPrivateDataSize=64;
   return STATUS_SUCCESS;
  }
 case DXGKQAITYPE_DISPLAY_DRIVERCAPS_EXTENSION:
  if(q->OutputDataSize<sizeof(DXGK_DISPLAY_DRIVERCAPS_EXTENSION))return STATUS_BUFFER_TOO_SMALL;
  RtlZeroMemory(q->pOutputData,sizeof(DXGK_DISPLAY_DRIVERCAPS_EXTENSION));
  return STATUS_SUCCESS;
 case DXGKQAITYPE_PHYSICALADAPTERCAPS:
  if(q->OutputDataSize<sizeof(DXGK_PHYSICALADAPTERCAPS))return STATUS_BUFFER_TOO_SMALL;
  {
   auto c=(DXGK_PHYSICALADAPTERCAPS*)q->pOutputData;*c={};
   c->NumExecutionNodes=1;c->PagingNodeIndex=0;c->DxgkPhysicalAdapterHandle=a->dx.DeviceHandle;
   return STATUS_SUCCESS;
  }
 case DXGKQAITYPE_HISTORYBUFFERPRECISION:
  if(q->OutputDataSize<sizeof(UINT))return STATUS_BUFFER_TOO_SMALL;
  *(UINT*)q->pOutputData=sizeof(UINT64);
  return STATUS_SUCCESS;
 default:
  return STATUS_NOT_SUPPORTED;
 }
}
void InstallAdapter(DRIVER_INITIALIZATION_DATA& d){
 d.DxgkDdiAddDevice=Add;d.DxgkDdiStartDevice=Start;d.DxgkDdiStopDevice=Stop;
 d.DxgkDdiStopDeviceAndReleasePostDisplayOwnership=StopAndRelease;
 d.DxgkDdiSystemDisplayEnable=SysDisplayEnable;d.DxgkDdiSystemDisplayWrite=SysDisplayWrite;
 d.DxgkDdiRemoveDevice=Remove;d.DxgkDdiSetPowerState=Power;d.DxgkDdiQueryAdapterInfo=Query;
 d.DxgkDdiResetFromTimeout=[](HANDLE h)->NTSTATUS{InterlockedExchange(&((Adapter*)h)->fault,1);return Stop(h);};
 d.DxgkDdiRestartFromTimeout=Restart;
 d.DxgkDdiResetDevice=[](PVOID h){InterlockedExchange(&((Adapter*)h)->fault,1);};
 d.DxgkDdiUnload=[](){};
}
