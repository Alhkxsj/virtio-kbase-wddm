#include "vkb.h"
// Fail closed for rendering DDIs outside the diagnostic milestone.
template<class F> struct Unsupported;
template<class... A> struct Unsupported<NTSTATUS(*)(A...)>{
 static NTSTATUS Call(A...){return STATUS_NOT_SUPPORTED;}
};
#define DEFER(name) d.DxgkDdi##name=Unsupported<decltype(d.DxgkDdi##name)>::Call
extern "C" DRIVER_INITIALIZE DriverEntry;
extern "C" NTSTATUS DriverEntry(PDRIVER_OBJECT driver,PUNICODE_STRING path){
 DRIVER_INITIALIZATION_DATA d{};
 d.Version=DXGKDDI_INTERFACE_VERSION_WDDM2_2;
 InstallAdapter(d);InstallIrq(d);InstallEscape(d);InstallVidpn(d);
 DEFER(DispatchIoRequest);
 DEFER(CreateAllocation);DEFER(OpenAllocation);DEFER(CloseAllocation);
 DEFER(DescribeAllocation);DEFER(DestroyAllocation);DEFER(GetStandardAllocationDriverData);
 DEFER(BuildPagingBuffer);
 DEFER(Present);DEFER(Render);DEFER(Patch);DEFER(SubmitCommand);
 DEFER(SetPointerPosition);DEFER(SetPointerShape);DEFER(PreemptCommand);
 DEFER(CollectDbgInfo);DEFER(GetScanLine);
 DEFER(SubmitCommandVirtual);
 DEFER(CancelCommand);DEFER(ResetEngine);DEFER(QueryEngineStatus);
 DEFER(CalibrateGpuClock);
 d.DxgkDdiSetStablePowerState=[](HANDLE,const DXGKARG_SETSTABLEPOWERSTATE*){};
 return DxgkInitialize(driver,path,&d);
}
