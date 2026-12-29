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
static NTSTATUS Query(HANDLE,const DXGKARG_QUERYADAPTERINFO* q){
 if(q->Type==DXGKQAITYPE_DRIVERCAPS&&q->OutputDataSize>=sizeof(DXGK_DRIVERCAPS)){
  auto c=(DXGK_DRIVERCAPS*)q->pOutputData;*c={};
  c->WDDMVersion=DXGKDDI_WDDMv2_2;c->GpuEngineTopology.NbAsymetricProcessingNodes=1;
  c->HighestAcceptableAddress.QuadPart=MAXLONGLONG;
  return STATUS_SUCCESS;
 }
 return STATUS_NOT_SUPPORTED;
}
void InstallAdapter(DRIVER_INITIALIZATION_DATA& d){
 d.DxgkDdiAddDevice=Add;d.DxgkDdiStartDevice=Start;d.DxgkDdiStopDevice=Stop;
 d.DxgkDdiRemoveDevice=Remove;d.DxgkDdiSetPowerState=Power;d.DxgkDdiQueryAdapterInfo=Query;
 d.DxgkDdiResetFromTimeout=[](HANDLE h)->NTSTATUS{InterlockedExchange(&((Adapter*)h)->fault,1);return Stop(h);};
 d.DxgkDdiRestartFromTimeout=Restart;
 d.DxgkDdiResetDevice=[](PVOID h){InterlockedExchange(&((Adapter*)h)->fault,1);};
 d.DxgkDdiUnload=[](){};
}
