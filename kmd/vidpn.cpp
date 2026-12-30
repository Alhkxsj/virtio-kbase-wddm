#include "vkb.h"
static NTSTATUS Relations(PVOID,DXGK_CHILD_DESCRIPTOR* children,ULONG bytes){
 TraceReg(L"TraceRel",bytes);
 if(bytes<2*sizeof(*children))return STATUS_BUFFER_TOO_SMALL;
 RtlZeroMemory(children,bytes);
 children->ChildDeviceType=TypeVideoOutput;children->ChildUid=0;
 children->ChildCapabilities.HpdAwareness=HpdAwarenessInterruptible;
 children->ChildCapabilities.Type.VideoOutput.InterfaceTechnology=D3DKMDT_VOT_OTHER;
 children->ChildCapabilities.Type.VideoOutput.MonitorOrientationAwareness=D3DKMDT_MOA_NONE;
 children->ChildCapabilities.Type.VideoOutput.SupportsSdtvModes=FALSE;
 TraceReg(L"TraceStage",10);
 return STATUS_SUCCESS;
}
static NTSTATUS Child(PVOID,DXGK_CHILD_STATUS* c,BOOLEAN){
 TraceReg(L"TraceStage",11);
 if(c->ChildUid!=0)return STATUS_INVALID_PARAMETER;
 if(c->Type==StatusConnection){c->HotPlug.Connected=TRUE;return STATUS_SUCCESS;}
 if(c->Type==StatusRotation){c->Rotation.Angle=0;return STATUS_SUCCESS;}
 return STATUS_NOT_SUPPORTED;
}
static D3DKMDT_VIDEO_SIGNAL_INFO Signal(u32 w,u32 h){
 D3DKMDT_VIDEO_SIGNAL_INFO s{};
 u32 tw=w+160,th=h+30;
 s.VideoStandard=D3DKMDT_VSS_OTHER;s.TotalSize={tw,th};s.ActiveSize={w,h};
 s.VSyncFreq={60,1};s.HSyncFreq={th*60,1};s.PixelRate=u64(tw)*th*60;
 s.ScanLineOrdering=D3DDDI_VSSLO_PROGRESSIVE;return s;
}
static NTSTATUS MonitorModes(HANDLE ctx,const DXGKARG_RECOMMENDMONITORMODES* p){
 auto* a=(Adapter*)ctx;
 u32 w=a->dispW?a->dispW:1280u,h=a->dispH?a->dispH:720u;
 auto i=p->pMonitorSourceModeSetInterface;
 D3DKMDT_MONITOR_SOURCE_MODE* m=nullptr;
 auto s=i->pfnCreateNewModeInfo(p->hMonitorSourceModeSet,&m);
 if(!NT_SUCCESS(s))return s;
 m->VideoSignalInfo=Signal(w,h);m->ColorBasis=D3DKMDT_CB_SRGB;
 m->Origin=D3DKMDT_MCO_DRIVER;m->Preference=D3DKMDT_MP_PREFERRED;
 m->ColorCoeffDynamicRanges={8,8,8,0};
 s=i->pfnAddMode(p->hMonitorSourceModeSet,m);
 if(!NT_SUCCESS(s))i->pfnReleaseModeInfo(p->hMonitorSourceModeSet,m);
 return s;
}
static NTSTATUS Topology(Adapter*a,D3DKMDT_HVIDPN h,const DXGK_VIDPN_INTERFACE** v,SIZE_T* count){
 auto s=a->dx.DxgkCbQueryVidPnInterface(h,DXGK_VIDPN_INTERFACE_VERSION_V1,v);
 if(!NT_SUCCESS(s))return s;
 D3DKMDT_HVIDPNTOPOLOGY t{};
 const DXGK_VIDPNTOPOLOGY_INTERFACE* ti;
 s=(*v)->pfnGetTopology(h,&t,&ti);
 if(!NT_SUCCESS(s))return s;
 s=ti->pfnGetNumPaths(t,count);
 if(!NT_SUCCESS(s)||!*count)return s;
 if(*count!=1)return STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
 const D3DKMDT_VIDPN_PRESENT_PATH* path;
 s=ti->pfnAcquireFirstPathInfo(t,&path);
 if(!NT_SUCCESS(s))return s;
 bool valid=path->VidPnSourceId==0&&path->VidPnTargetId==0;
 ti->pfnReleasePathInfo(t,path);
 return valid?STATUS_SUCCESS:STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
}
static bool SourceHasPinnedMode(const DXGK_VIDPN_INTERFACE* v,D3DKMDT_HVIDPN vidpn){
 D3DKMDT_HVIDPNSOURCEMODESET set{};
 const DXGK_VIDPNSOURCEMODESET_INTERFACE* i=nullptr;
 if(!NT_SUCCESS(v->pfnAcquireSourceModeSet(vidpn,0,&set,&i)))return false;
 const D3DKMDT_VIDPN_SOURCE_MODE* pinned=nullptr;
 const bool hasPinned=NT_SUCCESS(i->pfnAcquirePinnedModeInfo(set,&pinned))&&pinned!=nullptr;
 if(pinned)i->pfnReleaseModeInfo(set,pinned);
 v->pfnReleaseSourceModeSet(vidpn,set);
 return hasPinned;
}
static bool TargetHasPinnedMode(const DXGK_VIDPN_INTERFACE* v,D3DKMDT_HVIDPN vidpn){
 D3DKMDT_HVIDPNTARGETMODESET set{};
 const DXGK_VIDPNTARGETMODESET_INTERFACE* i=nullptr;
 if(!NT_SUCCESS(v->pfnAcquireTargetModeSet(vidpn,0,&set,&i)))return false;
 const D3DKMDT_VIDPN_TARGET_MODE* pinned=nullptr;
 const bool hasPinned=NT_SUCCESS(i->pfnAcquirePinnedModeInfo(set,&pinned))&&pinned!=nullptr;
 if(pinned)i->pfnReleaseModeInfo(set,pinned);
 v->pfnReleaseTargetModeSet(vidpn,set);
 return hasPinned;
}
static NTSTATUS Modes(HANDLE ctx,const DXGKARG_ENUMVIDPNCOFUNCMODALITY* p){
 auto* a=(Adapter*)ctx;
 u32 w=a->dispW?a->dispW:1280u,h=a->dispH?a->dispH:720u;
 auto vidpn=p->hConstrainingVidPn;SIZE_T count=0;
 const DXGK_VIDPN_INTERFACE* v;
 auto s=Topology(a,vidpn,&v,&count);
 if(!NT_SUCCESS(s)||!count)return s;
 const bool skipSource=(p->EnumPivotType==D3DKMDT_EPT_VIDPNSOURCE&&p->EnumPivot.VidPnSourceId==0)||
  SourceHasPinnedMode(v,vidpn);
 if(!skipSource){
  const DXGK_VIDPNSOURCEMODESET_INTERFACE* i;
  D3DKMDT_HVIDPNSOURCEMODESET set;
  s=v->pfnCreateNewSourceModeSet(vidpn,0,&set,&i);
  if(!NT_SUCCESS(s))return s;
  D3DKMDT_VIDPN_SOURCE_MODE* m;
  s=i->pfnCreateNewModeInfo(set,&m);
  if(NT_SUCCESS(s)){
   m->Type=D3DKMDT_RMT_GRAPHICS;
   auto& g=m->Format.Graphics;
   g.PrimSurfSize=g.VisibleRegionSize={w,h};g.Stride=w*4u;
   g.PixelFormat=D3DDDIFMT_A8R8G8B8;g.ColorBasis=D3DKMDT_CB_SCRGB;g.PixelValueAccessMode=D3DKMDT_PVAM_DIRECT;
   s=i->pfnAddMode(set,m);
   if(!NT_SUCCESS(s))i->pfnReleaseModeInfo(set,m);
  }
  if(!NT_SUCCESS(s)){v->pfnReleaseSourceModeSet(vidpn,set);return s;}
  s=v->pfnAssignSourceModeSet(vidpn,0,set);
  // Assign consumes the handle on success and on post-validation errors; only release on invalid-input errors.
  if(s==STATUS_GRAPHICS_INVALID_VIDPN||s==STATUS_GRAPHICS_INVALID_VIDEO_PRESENT_SOURCE||
     s==STATUS_GRAPHICS_INVALID_VIDPN_SOURCEMODESET){
   v->pfnReleaseSourceModeSet(vidpn,set);
  }
  if(!NT_SUCCESS(s))return s;
 }
 const bool skipTarget=(p->EnumPivotType==D3DKMDT_EPT_VIDPNTARGET&&p->EnumPivot.VidPnTargetId==0)||
  TargetHasPinnedMode(v,vidpn);
 if(!skipTarget){
  const DXGK_VIDPNTARGETMODESET_INTERFACE* i;
  D3DKMDT_HVIDPNTARGETMODESET set;
  s=v->pfnCreateNewTargetModeSet(vidpn,0,&set,&i);
  if(!NT_SUCCESS(s))return s;
  D3DKMDT_VIDPN_TARGET_MODE* m;
  s=i->pfnCreateNewModeInfo(set,&m);
  if(NT_SUCCESS(s)){
   m->VideoSignalInfo=Signal(w,h);m->Preference=D3DKMDT_MP_PREFERRED;
   s=i->pfnAddMode(set,m);
   if(!NT_SUCCESS(s))i->pfnReleaseModeInfo(set,m);
  }
  if(!NT_SUCCESS(s)){v->pfnReleaseTargetModeSet(vidpn,set);return s;}
  s=v->pfnAssignTargetModeSet(vidpn,0,set);
  if(s==STATUS_GRAPHICS_INVALID_VIDPN||s==STATUS_GRAPHICS_INVALID_VIDEO_PRESENT_TARGET||
     s==STATUS_GRAPHICS_INVALID_VIDPN_TARGETMODESET){
   v->pfnReleaseTargetModeSet(vidpn,set);
  }
  if(!NT_SUCCESS(s))return s;
 }
 return STATUS_SUCCESS;
}
static NTSTATUS SetVisibility(HANDLE h,const DXGKARG_SETVIDPNSOURCEVISIBILITY* p){
 if(!p||p->VidPnSourceId!=0)return STATUS_INVALID_PARAMETER;
 auto* a=(Adapter*)h;
 if(KeGetCurrentIrql()>APC_LEVEL)return STATUS_INVALID_DEVICE_STATE;
 AdapterPin lifetime(a);if(!lifetime.a)return STATUS_DELETE_PENDING;
 DeviceLock guard(a);
 a->visible=p->Visible!=FALSE;
 if(a->online&&!a->fault&&a->activePrimary){
  if(a->visible&&!EnsureScanout(a,a->activePrimary))return STATUS_IO_DEVICE_ERROR;
  if(!ApplyScanout(a,a->activePrimary,a->visible))return STATUS_IO_DEVICE_ERROR;
 }
 return STATUS_SUCCESS;
}
static NTSTATUS SetAddress(HANDLE h,const DXGKARG_SETVIDPNSOURCEADDRESS* p){
 if(!p||p->VidPnSourceId!=0)return STATUS_INVALID_PARAMETER;
 auto* a=(Adapter*)h;
 if(!p->hAllocation||!a->online)return STATUS_INVALID_PARAMETER;
 if(KeGetCurrentIrql()!=PASSIVE_LEVEL){
  SignalFlip(a,p->hAllocation);
  return STATUS_SUCCESS;
 }
 AdapterPin lifetime(a);if(!lifetime.a)return STATUS_DELETE_PENDING;
 bool shown=false;
 {
  DeviceLock guard(a);
  auto al=Allocation(a,p->hAllocation);
  if(!al||!al->primary||!al->dxgiFormat)return STATUS_INVALID_PARAMETER;
  InterlockedExchangePointer(&a->pendingFlip,nullptr);
  if(!a->online||a->fault)return STATUS_DEVICE_NOT_READY;
  if(!EnsureScanout(a,al))return STATUS_DEVICE_NOT_READY;
  if(a->visible){
   if(!ApplyScanout(a,al,true))return STATUS_IO_DEVICE_ERROR;
   shown=true;
  }
  SetActivePrimary(a,al);
 }
 if(shown)NotifyVsync(a);
 return STATUS_SUCCESS;
}
static NTSTATUS CtrlIrq(HANDLE h,DXGK_INTERRUPT_TYPE type,BOOLEAN enable){
 auto* a=(Adapter*)h;
 if(type==DXGK_INTERRUPT_CRTC_VSYNC){
  InterlockedExchange(&a->vsyncEnabled,enable?1:0);
 }
 return STATUS_SUCCESS;
}
void InstallVidpn(DRIVER_INITIALIZATION_DATA& d){
 d.DxgkDdiQueryChildRelations=Relations;d.DxgkDdiQueryChildStatus=Child;
 d.DxgkDdiQueryDeviceDescriptor=[](PVOID,ULONG uid,DXGK_DEVICE_DESCRIPTOR*)->NTSTATUS{TraceReg(L"TraceDesc",uid+1);return STATUS_GRAPHICS_CHILD_DESCRIPTOR_NOT_SUPPORTED;};
 d.DxgkDdiRecommendMonitorModes=MonitorModes;
 d.DxgkDdiIsSupportedVidPn=[](HANDLE a,DXGKARG_ISSUPPORTEDVIDPN* p)->NTSTATUS{
 const DXGK_VIDPN_INTERFACE* v;SIZE_T count=0;
 p->IsVidPnSupported=!p->hDesiredVidPn||NT_SUCCESS(Topology((Adapter*)a,p->hDesiredVidPn,&v,&count));return STATUS_SUCCESS;};
 d.DxgkDdiRecommendFunctionalVidPn=[](HANDLE,const DXGKARG_RECOMMENDFUNCTIONALVIDPN*)->NTSTATUS{return STATUS_GRAPHICS_NO_RECOMMENDED_FUNCTIONAL_VIDPN;};
 d.DxgkDdiEnumVidPnCofuncModality=Modes;
 d.DxgkDdiCommitVidPn=[](HANDLE,const DXGKARG_COMMITVIDPN* p)->NTSTATUS{
  return (p&&(p->AffectedVidPnSourceId==0||p->AffectedVidPnSourceId==D3DDDI_ID_ALL))?STATUS_SUCCESS:STATUS_NOT_SUPPORTED;};
 d.DxgkDdiUpdateActiveVidPnPresentPath=[](HANDLE,const DXGKARG_UPDATEACTIVEVIDPNPRESENTPATH* p)->NTSTATUS{
  return (p&&p->VidPnPresentPathInfo.VidPnSourceId==0&&p->VidPnPresentPathInfo.VidPnTargetId==0)?STATUS_SUCCESS:STATUS_NOT_SUPPORTED;};
 d.DxgkDdiQueryVidPnHWCapability=[](HANDLE,DXGKARG_QUERYVIDPNHWCAPABILITY* p)->NTSTATUS{
  if(!p)return STATUS_INVALID_PARAMETER;
  p->VidPnHWCaps.DriverRotation=0;p->VidPnHWCaps.DriverScaling=0;p->VidPnHWCaps.DriverCloning=0;
  p->VidPnHWCaps.DriverColorConvert=0;p->VidPnHWCaps.DriverLinkedAdapaterOutput=0;p->VidPnHWCaps.DriverRemoteDisplay=0;
  return STATUS_SUCCESS;};
 d.DxgkDdiSetVidPnSourceVisibility=SetVisibility;
 d.DxgkDdiSetVidPnSourceAddress=SetAddress;
 d.DxgkDdiControlInterrupt=CtrlIrq;
}
