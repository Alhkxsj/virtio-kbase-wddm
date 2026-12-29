#include "vkb.h"
static u32 BppForFormat(D3DDDIFORMAT f){
 switch(f){
 case D3DDDIFMT_A8R8G8B8:
 case D3DDDIFMT_X8R8G8B8:
 case D3DDDIFMT_A8B8G8R8:
 case D3DDDIFMT_X8B8G8R8:
  return 4;
 case D3DDDIFMT_R5G6B5:
  return 2;
 default:
  return 4;
 }
}
static void MapVirtioFmt(D3DDDIFORMAT f,u32* vfmt,u32* fourcc){
 switch(f){
 case D3DDDIFMT_A8R8G8B8:
  *vfmt=kFmtB8G8R8A8;*fourcc=kFourccArgb8888;break;
 default:
  *vfmt=kFmtB8G8R8X8;*fourcc=kFourccXrgb8888;break;
 }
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
   priv->primary=1;
   priv->width=s->Width;priv->height=s->Height;
   priv->stride=s->Width*BppForFormat(s->Format);
   priv->vidPnSourceId=s->VidPnSourceId;
   MapVirtioFmt(s->Format,&priv->format,&priv->fourcc);
   return STATUS_SUCCESS;
  }
 case D3DKMDT_STANDARDALLOCATION_SHADOWSURFACE:
  if(!p->pCreateShadowSurfaceData)return STATUS_INVALID_PARAMETER;
  {
   auto* s=p->pCreateShadowSurfaceData;
   priv->width=s->Width;priv->height=s->Height;
   priv->stride=s->Width*BppForFormat(s->Format);
   s->Pitch=priv->stride;
   MapVirtioFmt(s->Format,&priv->format,&priv->fourcc);
   return STATUS_SUCCESS;
  }
 case D3DKMDT_STANDARDALLOCATION_STAGINGSURFACE:
  if(!p->pCreateStagingSurfaceData)return STATUS_INVALID_PARAMETER;
  {
   auto* s=p->pCreateStagingSurfaceData;
   priv->width=s->Width;priv->height=s->Height;
   priv->stride=s->Width*4u;
   s->Pitch=priv->stride;
   priv->format=kFmtB8G8R8X8;priv->fourcc=kFourccXrgb8888;
   return STATUS_SUCCESS;
  }
 case D3DKMDT_STANDARDALLOCATION_GDISURFACE:
  if(!p->pCreateGdiSurfaceData)return STATUS_INVALID_PARAMETER;
  {
   auto* s=p->pCreateGdiSurfaceData;
   priv->width=s->Width;priv->height=s->Height;
   priv->stride=s->Width*BppForFormat(s->Format);
   s->Pitch=priv->stride;
   MapVirtioFmt(s->Format,&priv->format,&priv->fourcc);
   return STATUS_SUCCESS;
  }
 default:
  return STATUS_NOT_SUPPORTED;
 }
}
static NTSTATUS CreateAlloc(HANDLE ctx,DXGKARG_CREATEALLOCATION* p){
 if(!p||!p->NumAllocations||!p->pAllocationInfo)return STATUS_INVALID_PARAMETER;
 auto* a=(Adapter*)ctx;
 for(UINT i=0;i<p->NumAllocations;i++){
  auto& info=p->pAllocationInfo[i];
  auto* al=(VkbAlloc*)ExAllocatePool2(POOL_FLAG_NON_PAGED,sizeof(VkbAlloc),'lAkV');
  if(!al){
   for(UINT j=0;j<i;j++){
    auto* prev=(VkbAlloc*)p->pAllocationInfo[j].hAllocation;
    if(prev){
     KeWaitForSingleObject(&a->lock,Executive,KernelMode,FALSE,nullptr);
     DestroyDmaHeapScanout(a,prev);
     KeReleaseMutex(&a->lock,FALSE);
     ExFreePool(prev);
     p->pAllocationInfo[j].hAllocation=nullptr;
    }
   }
   return STATUS_INSUFFICIENT_RESOURCES;
  }
  al->magic=kAllocMagic;
  al->d3dFmt=D3DDDIFMT_A8R8G8B8;
  al->vidPnSourceId=D3DDDI_ID_UNINITIALIZED;
  if(info.pPrivateDriverData&&info.PrivateDriverDataSize>=sizeof(VkbAllocPriv)){
   auto* priv=(const VkbAllocPriv*)info.pPrivateDriverData;
   if(priv->magic==kAllocMagic){
    al->primary=priv->primary!=0;
    al->width=priv->width;al->height=priv->height;al->stride=priv->stride;
    al->format=priv->format;al->fourcc=priv->fourcc;
    al->vidPnSourceId=priv->vidPnSourceId;
   }
  }
  u64 sz=u64(al->stride)*u64(al->height);
  if(!sz)sz=PAGE_SIZE;
  sz=(sz+PAGE_SIZE-1)&~u64(PAGE_SIZE-1);
  al->size=sz;
  if(al->primary){
   KeWaitForSingleObject(&a->lock,Executive,KernelMode,FALSE,nullptr);
   bool ok=CreateDmaHeapScanout(a,al);
   KeReleaseMutex(&a->lock,FALSE);
   if(!ok){
    ExFreePool(al);
    for(UINT j=0;j<i;j++){
     auto* prev=(VkbAlloc*)p->pAllocationInfo[j].hAllocation;
     if(prev){
      KeWaitForSingleObject(&a->lock,Executive,KernelMode,FALSE,nullptr);
      DestroyDmaHeapScanout(a,prev);
      KeReleaseMutex(&a->lock,FALSE);
      ExFreePool(prev);
      p->pAllocationInfo[j].hAllocation=nullptr;
     }
    }
    return STATUS_INSUFFICIENT_RESOURCES;
   }
  }
  info.hAllocation=al;
  info.Size=(SIZE_T)al->size;
  info.Alignment=PAGE_SIZE;
  info.SupportedReadSegmentSet=1;
  info.SupportedWriteSegmentSet=1;
  info.EvictionSegmentSet=0;
  info.PreferredSegment.Value=1;
  info.HintedBank.Value=0;
  info.AllocationPriority=al->primary?D3DDDI_ALLOCATIONPRIORITY_MAXIMUM:D3DDDI_ALLOCATIONPRIORITY_NORMAL;
  info.Flags.Value=0;
  info.Flags.CpuVisible=1;
 }
 return STATUS_SUCCESS;
}
static NTSTATUS DestroyAlloc(HANDLE ctx,const DXGKARG_DESTROYALLOCATION* p){
 if(!p)return STATUS_INVALID_PARAMETER;
 auto* a=(Adapter*)ctx;
 for(UINT i=0;i<p->NumAllocations;i++){
  auto* al=(VkbAlloc*)p->pAllocationList[i];
  if(!al||al->magic!=kAllocMagic)continue;
  if(al->resId||al->hostBoId||a->activePrimary==al){
   KeWaitForSingleObject(&a->lock,Executive,KernelMode,FALSE,nullptr);
   DestroyDmaHeapScanout(a,al);
   KeReleaseMutex(&a->lock,FALSE);
  }
  al->magic=0;
  ExFreePool(al);
 }
 return STATUS_SUCCESS;
}
static NTSTATUS DescribeAlloc(HANDLE,DXGKARG_DESCRIBEALLOCATION* p){
 if(!p||!p->hAllocation)return STATUS_INVALID_PARAMETER;
 auto* al=(VkbAlloc*)p->hAllocation;
 if(al->magic!=kAllocMagic)return STATUS_INVALID_PARAMETER;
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
static NTSTATUS OpenAlloc(HANDLE hDevice,const DXGKARG_OPENALLOCATION* p){
 if(!hDevice||!p)return STATUS_INVALID_PARAMETER;
 auto* a=(Adapter*)hDevice;
 for(UINT i=0;i<p->NumAllocations;i++){
  DXGKARGCB_GETHANDLEDATA ghd{};
  ghd.hObject=p->pOpenAllocation[i].hAllocation;
  ghd.Type=DXGK_HANDLE_ALLOCATION;
  ghd.Flags.Value=0;
  p->pOpenAllocation[i].hDeviceSpecificAllocation=a->dx.DxgkCbGetHandleData(&ghd);
 }
 return STATUS_SUCCESS;
}
static NTSTATUS CloseAlloc(HANDLE,const DXGKARG_CLOSEALLOCATION*){return STATUS_SUCCESS;}
static NTSTATUS PresentDdi(HANDLE,DXGKARG_PRESENT* p){
 if(!p)return STATUS_INVALID_PARAMETER;
 // Zero-copy path: no CPU blit inside Present. Advance DMA buffer minimally.
 if(p->pDmaBuffer&&p->DmaSize>=sizeof(u32)){
  *(u32*)p->pDmaBuffer=0;
  p->pDmaBuffer=(PUCHAR)p->pDmaBuffer+sizeof(u32);
 }
 return STATUS_SUCCESS;
}
static NTSTATUS RenderDdi(HANDLE,DXGKARG_RENDER* p){
 if(!p)return STATUS_INVALID_PARAMETER;
 if(p->pDmaBuffer&&p->DmaSize>=sizeof(u32)){
  *(u32*)p->pDmaBuffer=0;
  p->pDmaBuffer=(PUCHAR)p->pDmaBuffer+sizeof(u32);
 }
 return STATUS_SUCCESS;
}
static NTSTATUS PatchDdi(HANDLE,const DXGKARG_PATCH*){return STATUS_SUCCESS;}
static NTSTATUS GetScanLineDdi(HANDLE,DXGKARG_GETSCANLINE* p){
 if(!p||p->VidPnTargetId!=0)return STATUS_INVALID_PARAMETER;
 p->InVerticalBlank=FALSE;
 p->ScanLine=0;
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
