#include "vkb.h"
// Fail closed for rendering DDIs outside the diagnostic milestone.
template<ULONG Id,class F> struct Unsupported;
template<ULONG Id,class... A> struct Unsupported<Id,NTSTATUS(*)(A...)>{
 static NTSTATUS Call(A...){TraceReg(L"TraceDefer",Id);return STATUS_NOT_SUPPORTED;}
};
#define DEFER(id,name) d.DxgkDdi##name=Unsupported<id,decltype(d.DxgkDdi##name)>::Call
extern "C" DRIVER_INITIALIZE DriverEntry;
extern "C" NTSTATUS DriverEntry(PDRIVER_OBJECT driver,PUNICODE_STRING path){
 DRIVER_INITIALIZATION_DATA d{};
 d.Version=DXGKDDI_INTERFACE_VERSION_WDDM2_2;
 InstallAdapter(d);InstallIrq(d);InstallEscape(d);InstallVidpn(d);
 DEFER(1,DispatchIoRequest);
 DEFER(2,CreateAllocation);DEFER(3,OpenAllocation);DEFER(4,CloseAllocation);
 DEFER(5,DescribeAllocation);DEFER(6,DestroyAllocation);DEFER(7,GetStandardAllocationDriverData);
 DEFER(8,BuildPagingBuffer);
 DEFER(9,Present);DEFER(10,Render);DEFER(11,Patch);DEFER(12,SubmitCommand);
 DEFER(13,SetPointerPosition);DEFER(14,SetPointerShape);DEFER(15,PreemptCommand);
 DEFER(16,CollectDbgInfo);DEFER(17,GetScanLine);
 DEFER(18,SubmitCommandVirtual);
 DEFER(19,CancelCommand);DEFER(20,ResetEngine);DEFER(21,QueryEngineStatus);
 DEFER(22,CalibrateGpuClock);
 d.DxgkDdiSetStablePowerState=[](HANDLE,const DXGKARG_SETSTABLEPOWERSTATE*){};
 return DxgkInitialize(driver,path,&d);
}
