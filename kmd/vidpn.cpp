#include "vkb.h"
#include "pinned_mode.h"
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
 u32 tw=w+160,th=h+blankLines;
 s.VideoStandard=D3DKMDT_VSS_OTHER;s.TotalSize={tw,th};s.ActiveSize={w,h};
 s.VSyncFreq={refreshHz,1};s.HSyncFreq={th*refreshHz,1};s.PixelRate=u64(tw)*th*refreshHz;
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
static bool ValidPath(const D3DKMDT_VIDPN_PRESENT_PATH& path){
 const auto& t=path.ContentTransformation;
 return !path.VidPnSourceId&&!path.VidPnTargetId&&
  (t.Scaling==D3DKMDT_VPPS_IDENTITY||t.Scaling==D3DKMDT_VPPS_UNPINNED||t.Scaling==D3DKMDT_VPPS_NOTSPECIFIED)&&
  (t.Rotation==D3DKMDT_VPPR_IDENTITY||t.Rotation==D3DKMDT_VPPR_UNPINNED||t.Rotation==D3DKMDT_VPPR_NOTSPECIFIED);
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
 bool valid=ValidPath(*path);
 s=ti->pfnReleasePathInfo(t,path);
 if(!NT_SUCCESS(s))return s;
 return valid?STATUS_SUCCESS:STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
}
static NTSTATUS CheckModes(const DXGK_VIDPN_INTERFACE* v,D3DKMDT_HVIDPN vidpn,u32 w,u32 h,
                           bool& skipSource,bool& skipTarget){
 // Check both ends before replacing either set.
 NTSTATUS s;
 if(!skipSource){
  s=QueryPinnedMode<D3DKMDT_HVIDPNSOURCEMODESET,DXGK_VIDPNSOURCEMODESET_INTERFACE,
   D3DKMDT_VIDPN_SOURCE_MODE>(vidpn,v->pfnAcquireSourceModeSet,v->pfnReleaseSourceModeSet,skipSource,
    [w,h](const D3DKMDT_VIDPN_SOURCE_MODE& m)->NTSTATUS{
     if(m.Type!=D3DKMDT_RMT_GRAPHICS)return STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED;
     const auto& g=m.Format.Graphics;
     return g.PrimSurfSize.cx==w&&g.PrimSurfSize.cy==h&&g.VisibleRegionSize.cx==w&&g.VisibleRegionSize.cy==h&&
      g.Stride>=w*4u&&!(g.Stride%4u)&&g.PixelValueAccessMode==D3DKMDT_PVAM_DIRECT&&
      (g.PixelFormat==D3DDDIFMT_A8R8G8B8||g.PixelFormat==D3DDDIFMT_X8R8G8B8)?
      STATUS_SUCCESS:STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED;
    });
  if(!NT_SUCCESS(s))return s;
 }
 if(!skipTarget){
  s=QueryPinnedMode<D3DKMDT_HVIDPNTARGETMODESET,DXGK_VIDPNTARGETMODESET_INTERFACE,
   D3DKMDT_VIDPN_TARGET_MODE>(vidpn,v->pfnAcquireTargetModeSet,v->pfnReleaseTargetModeSet,skipTarget,
    [w,h](const D3DKMDT_VIDPN_TARGET_MODE& m)->NTSTATUS{
     const auto& signal=m.VideoSignalInfo;
     return signal.ActiveSize.cx==w&&signal.ActiveSize.cy==h&&
      signal.ScanLineOrdering==D3DDDI_VSSLO_PROGRESSIVE&&signal.VSyncFreq.Denominator&&
      signal.VSyncFreq.Numerator==u64(refreshHz)*signal.VSyncFreq.Denominator?
      STATUS_SUCCESS:STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED;
    });
  if(!NT_SUCCESS(s))return s;
 }
 return STATUS_SUCCESS;
}
static NTSTATUS ValidateVidPn(Adapter* a,D3DKMDT_HVIDPN vidpn,bool* connected=nullptr){
 const DXGK_VIDPN_INTERFACE* v;
 SIZE_T count=0;
 auto s=Topology(a,vidpn,&v,&count);
 if(!NT_SUCCESS(s)||!count)return s;
 if(connected)*connected=true;
 bool source=false,target=false;
 return CheckModes(v,vidpn,a->dispW?a->dispW:1280u,a->dispH?a->dispH:720u,source,target);
}
static NTSTATUS Modes(HANDLE ctx,const DXGKARG_ENUMVIDPNCOFUNCMODALITY* p){
 auto* a=(Adapter*)ctx;
 u32 w=a->dispW?a->dispW:1280u,h=a->dispH?a->dispH:720u;
 auto vidpn=p->hConstrainingVidPn;SIZE_T count=0;
 const DXGK_VIDPN_INTERFACE* v;
 auto s=Topology(a,vidpn,&v,&count);
 if(!NT_SUCCESS(s)||!count)return s;
 bool skipSource=p->EnumPivotType==D3DKMDT_EPT_VIDPNSOURCE&&p->EnumPivot.VidPnSourceId==0;
 bool skipTarget=p->EnumPivotType==D3DKMDT_EPT_VIDPNTARGET&&p->EnumPivot.VidPnTargetId==0;
 s=CheckModes(v,vidpn,w,h,skipSource,skipTarget);
 if(!NT_SUCCESS(s))return s;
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
 if(!h||!p||(p->VidPnSourceId!=0&&p->VidPnSourceId!=D3DDDI_ID_ALL))return STATUS_INVALID_PARAMETER;
 auto* a=(Adapter*)h;
 if(KeGetCurrentIrql()>APC_LEVEL)return STATUS_INVALID_DEVICE_STATE;
 AdapterPin lifetime(a);if(!lifetime.a)return STATUS_DELETE_PENDING;
 DeviceLock guard(a);
 InterlockedIncrement(p->Visible?&a->showCalls:&a->hideCalls);
 return SetScanoutVisibility(a,p->Visible!=FALSE)?STATUS_SUCCESS:STATUS_IO_DEVICE_ERROR;
}
static NTSTATUS SelectPrimary(Adapter* a,HANDLE token,LONGLONG address=0){
 AdapterPin lifetime(a);if(!lifetime.a)return STATUS_DELETE_PENDING;
 {
  DeviceLock guard(a);
  auto al=Allocation(a,token);
  if(!al||!al->primary||!al->dxgiFormat)return STATUS_INVALID_PARAMETER;
  if(!a->online||a->fault)return STATUS_DEVICE_NOT_READY;
  // Retire older flips before blocking on the host. An ISR can queue a
  // newer address during transfer and the worker must still see it.
  a->flips.clear();
  if(!EnsureScanout(a,al))return STATUS_DEVICE_NOT_READY;
  if(a->visible){
   if(!ApplyScanout(a,al,true))return STATUS_IO_DEVICE_ERROR;
  }
  SetActivePrimary(a,al,address);
 }
 return STATUS_SUCCESS;
}
static NTSTATUS SetAddress(HANDLE h,const DXGKARG_SETVIDPNSOURCEADDRESS* p){
 if(!h||!p||p->VidPnSourceId!=0)return STATUS_INVALID_PARAMETER;
 auto* a=(Adapter*)h;
 InterlockedIncrement(&a->addressCalls);
 if(p->PrimaryAddress.QuadPart)InterlockedIncrement(&a->nonzeroAddresses);
 if(!p->hAllocation||!a->online)return STATUS_INVALID_PARAMETER;
 if(KeGetCurrentIrql()!=PASSIVE_LEVEL){
  return SignalFlip(a,p->hAllocation,p->PrimaryAddress.QuadPart)?STATUS_SUCCESS:STATUS_INSUFFICIENT_RESOURCES;
 }
 return SelectPrimary(a,p->hAllocation,p->PrimaryAddress.QuadPart);
}
static NTSTATUS CtrlIrq(HANDLE h,DXGK_INTERRUPT_TYPE type,BOOLEAN enable){
 auto* a=(Adapter*)h;
 if(type==DXGK_INTERRUPT_CRTC_VSYNC){
  const LONG value=enable?1:0;
  if(InterlockedExchange(&a->vsyncEnabled,value)!=value)WakeDisplayWorker(a);
 }
 return STATUS_SUCCESS;
}
void InstallVidpn(DRIVER_INITIALIZATION_DATA& d){
 d.DxgkDdiQueryChildRelations=Relations;d.DxgkDdiQueryChildStatus=Child;
 d.DxgkDdiQueryDeviceDescriptor=[](PVOID,ULONG uid,DXGK_DEVICE_DESCRIPTOR*)->NTSTATUS{TraceReg(L"TraceDesc",uid+1);return STATUS_GRAPHICS_CHILD_DESCRIPTOR_NOT_SUPPORTED;};
 d.DxgkDdiRecommendMonitorModes=MonitorModes;
 d.DxgkDdiIsSupportedVidPn=[](HANDLE a,DXGKARG_ISSUPPORTEDVIDPN* p)->NTSTATUS{
  if(!a||!p)return STATUS_INVALID_PARAMETER;
  auto s=p->hDesiredVidPn?ValidateVidPn((Adapter*)a,p->hDesiredVidPn):STATUS_SUCCESS;
  p->IsVidPnSupported=NT_SUCCESS(s)?TRUE:FALSE;
  return s==STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY||s==STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED?STATUS_SUCCESS:s;};
 d.DxgkDdiRecommendFunctionalVidPn=[](HANDLE,const DXGKARG_RECOMMENDFUNCTIONALVIDPN*)->NTSTATUS{return STATUS_GRAPHICS_NO_RECOMMENDED_FUNCTIONAL_VIDPN;};
 d.DxgkDdiEnumVidPnCofuncModality=Modes;
 d.DxgkDdiCommitVidPn=[](HANDLE ctx,const DXGKARG_COMMITVIDPN* p)->NTSTATUS{
  if(!ctx||!p)return STATUS_INVALID_PARAMETER;
  if(p->AffectedVidPnSourceId!=0&&p->AffectedVidPnSourceId!=D3DDDI_ID_ALL)return STATUS_NOT_SUPPORTED;
  if(p->Flags.PathPoweredOff||!p->hFunctionalVidPn)return STATUS_SUCCESS;
  auto* a=static_cast<Adapter*>(ctx);
  InterlockedIncrement(&a->commits);
  bool connected=false;
  auto status=ValidateVidPn(a,p->hFunctionalVidPn,&connected);
  if(!NT_SUCCESS(status)||!connected||!p->hPrimaryAllocation)return status;
  InterlockedIncrement(&a->commitPrimaries);
  return SelectPrimary(a,p->hPrimaryAllocation);};
 d.DxgkDdiUpdateActiveVidPnPresentPath=[](HANDLE,const DXGKARG_UPDATEACTIVEVIDPNPRESENTPATH* p)->NTSTATUS{
  return (p&&ValidPath(p->VidPnPresentPathInfo))?STATUS_SUCCESS:STATUS_NOT_SUPPORTED;};
 d.DxgkDdiQueryVidPnHWCapability=[](HANDLE,DXGKARG_QUERYVIDPNHWCAPABILITY* p)->NTSTATUS{
  if(!p)return STATUS_INVALID_PARAMETER;
  p->VidPnHWCaps.DriverRotation=0;p->VidPnHWCaps.DriverScaling=0;p->VidPnHWCaps.DriverCloning=0;
  p->VidPnHWCaps.DriverColorConvert=0;p->VidPnHWCaps.DriverLinkedAdapaterOutput=0;p->VidPnHWCaps.DriverRemoteDisplay=0;
  return STATUS_SUCCESS;};
 d.DxgkDdiSetVidPnSourceVisibility=SetVisibility;
 d.DxgkDdiSetVidPnSourceAddress=SetAddress;
 d.DxgkDdiControlInterrupt=CtrlIrq;
}
