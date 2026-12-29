#include "vkb.h"
static NTSTATUS Relations(PVOID,DXGK_CHILD_DESCRIPTOR* children,ULONG bytes){
 if(bytes<2*sizeof(*children))return STATUS_BUFFER_TOO_SMALL;
 RtlZeroMemory(children,bytes);
 children->ChildDeviceType=TypeVideoOutput;children->ChildUid=1;
 children->ChildCapabilities.HpdAwareness=HpdAwarenessAlwaysConnected;
 children->ChildCapabilities.Type.VideoOutput.InterfaceTechnology=D3DKMDT_VOT_INTERNAL;
 return STATUS_SUCCESS;
}
static NTSTATUS Child(PVOID,DXGK_CHILD_STATUS* c,BOOLEAN){
 if(c->ChildUid!=1||c->Type!=StatusConnection)return STATUS_NOT_SUPPORTED;
 c->HotPlug.Connected=TRUE;return STATUS_SUCCESS;
}
static D3DKMDT_VIDEO_SIGNAL_INFO Signal(){
 D3DKMDT_VIDEO_SIGNAL_INFO s{};
 s.VideoStandard=D3DKMDT_VSS_OTHER;s.TotalSize={1650,750};s.ActiveSize={1280,720};
 s.VSyncFreq={60,1};s.HSyncFreq={45000,1};s.PixelRate=74250000;
 s.ScanLineOrdering=D3DDDI_VSSLO_PROGRESSIVE;return s;
}
static NTSTATUS Monitor(HANDLE,const DXGKARG_RECOMMENDMONITORMODES* p){
 auto i=p->pMonitorSourceModeSetInterface;
 D3DKMDT_MONITOR_SOURCE_MODE* m=nullptr;
 auto s=i->pfnCreateNewModeInfo(p->hMonitorSourceModeSet,&m);
 if(!NT_SUCCESS(s))return s;
 m->VideoSignalInfo=Signal();m->ColorBasis=D3DKMDT_CB_SRGB;
 m->Origin=D3DKMDT_MCO_DRIVER;m->Preference=D3DKMDT_MP_PREFERRED;
 m->ColorCoeffDynamicRanges={8,8,8,0};
 s=i->pfnAddMode(p->hMonitorSourceModeSet,m);
 if(!NT_SUCCESS(s))i->pfnReleaseModeInfo(p->hMonitorSourceModeSet,m);
 return s;
}
void InstallVidpn(DRIVER_INITIALIZATION_DATA& d){
 d.DxgkDdiQueryChildRelations=Relations;d.DxgkDdiQueryChildStatus=Child;
 d.DxgkDdiQueryDeviceDescriptor=[](PVOID,ULONG,DXGK_DEVICE_DESCRIPTOR*)->NTSTATUS{return STATUS_GRAPHICS_CHILD_DESCRIPTOR_NOT_SUPPORTED;};
 d.DxgkDdiRecommendMonitorModes=Monitor;
 d.DxgkDdiIsSupportedVidPn=[](HANDLE,DXGKARG_ISSUPPORTEDVIDPN* p)->NTSTATUS{p->IsVidPnSupported=TRUE;return STATUS_SUCCESS;};
 d.DxgkDdiRecommendFunctionalVidPn=[](HANDLE,const DXGKARG_RECOMMENDFUNCTIONALVIDPN*)->NTSTATUS{return STATUS_GRAPHICS_NO_RECOMMENDED_FUNCTIONAL_VIDPN;};
 d.DxgkDdiEnumVidPnCofuncModality=[](HANDLE,const DXGKARG_ENUMVIDPNCOFUNCMODALITY*)->NTSTATUS{return STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED;};
 d.DxgkDdiCommitVidPn=[](HANDLE,const DXGKARG_COMMITVIDPN* p)->NTSTATUS{return p->AffectedVidPnSourceId==0?STATUS_SUCCESS:STATUS_NOT_SUPPORTED;};
 d.DxgkDdiSetVidPnSourceVisibility=[](HANDLE h,const DXGKARG_SETVIDPNSOURCEVISIBILITY* p)->NTSTATUS{((Adapter*)h)->visible=p->Visible;return STATUS_SUCCESS;};
 d.DxgkDdiSetVidPnSourceAddress=[](HANDLE,const DXGKARG_SETVIDPNSOURCEADDRESS*)->NTSTATUS{return STATUS_NOT_SUPPORTED;};
 d.DxgkDdiControlInterrupt=[](HANDLE,DXGK_INTERRUPT_TYPE,BOOLEAN)->NTSTATUS{return STATUS_NOT_SUPPORTED;};
}
