#include "vkb.h"
static bool BoAllocDmaHeap(Adapter*a,u64 size,u32* outBoId,u64* outGpuVa){
 auto p=a->bars[2].va;
 auto shared=(volatile Shared*)p;
 auto rsp=(volatile BoAllocRsp*)(p+sizeof(Shared));
 rsp->len=sizeof(BoAllocRsp);rsp->ret=-1;rsp->bo_id=0;rsp->gpu_va=0;rsp->size=0;
 SubmitBoAlloc cmd{};
 cmd.prefix.h.type=0x207;cmd.prefix.h.ctx=1;cmd.prefix.a=sizeof(BoAllocReq);
 cmd.request={{5,sizeof(BoAllocReq),++a->seq,0},size,kBoFlagScanoutDmaHeap,0};
 KeMemoryBarrier();
 if(!Transfer(a,&cmd,sizeof cmd,0x1100))return false;
 KeMemoryBarrier();
 if(shared->seq!=a->seq||rsp->ret||!rsp->bo_id||!rsp->gpu_va)return false;
 *outBoId=rsp->bo_id;*outGpuVa=rsp->gpu_va;
 return true;
}
static bool BoFree(Adapter*a,u32 boId){
 if(!boId)return true;
 auto shared=(volatile Shared*)a->bars[2].va;
 SubmitBoFree cmd{};
 cmd.prefix.h.type=0x207;cmd.prefix.h.ctx=1;cmd.prefix.a=sizeof(BoFreeReq);
 cmd.request={{6,sizeof(BoFreeReq),++a->seq,0},boId,0};
 KeMemoryBarrier();
 if(!Transfer(a,&cmd,sizeof cmd,0x1100))return false;
 KeMemoryBarrier();
 return shared->seq==a->seq;
}
static bool ScanoutBind(Adapter*a,u32 boId,u32 resId,u32 w,u32 h,u32 stride,u32 fourcc){
 auto p=a->bars[2].va;
 auto shared=(volatile Shared*)p;
 auto rsp=(volatile ScanoutBindRsp*)(p+sizeof(Shared));
 rsp->len=sizeof(ScanoutBindRsp);rsp->ret=-1;
 SubmitScanoutBind cmd{};
 cmd.prefix.h.type=0x207;cmd.prefix.h.ctx=1;cmd.prefix.a=sizeof(ScanoutBindReq);
 cmd.request={{17,sizeof(ScanoutBindReq),++a->seq,0},boId,resId,w,h,stride,fourcc,0};
 KeMemoryBarrier();
 if(!Transfer(a,&cmd,sizeof cmd,0x1100))return false;
 KeMemoryBarrier();
 return shared->seq==a->seq&&rsp->ret==0;
}
bool CreateDmaHeapScanout(Adapter*a,VkbAlloc* al){
 if(!a->online||a->fault||!al||!al->width||!al->height||!al->stride)return false;
 u64 bytes=u64(al->stride)*u64(al->height);
 bytes=(bytes+PAGE_SIZE-1)&~u64(PAGE_SIZE-1);
 u32 boId=0;u64 gpuVa=0;
 if(!BoAllocDmaHeap(a,bytes,&boId,&gpuVa))return false;
 u32 resId=(u32)InterlockedIncrement(&a->nextResId);
 Blob b{{0x10c,0,0,1},resId,2,4,0,kBlobIdDmaHeap|u64(boId),bytes};
 if(!Transfer(a,&b,sizeof b,0x1100)){
  BoFree(a,boId);return false;
 }
 if(!ScanoutBind(a,boId,resId,al->width,al->height,al->stride,al->fourcc)){
  Pair unref{{0x102,0,0,1},resId,0};Transfer(a,&unref,sizeof unref,0x1100);
  BoFree(a,boId);return false;
 }
 al->hostBoId=boId;al->resId=resId;al->gpuVa=gpuVa;al->size=bytes;
 a->info.scanoutVa=gpuVa;WriteUInt32NoFence(&a->info.scanoutResId,resId);
 return true;
}
void DestroyDmaHeapScanout(Adapter*a,VkbAlloc* al){
 if(!al)return;
 if(a->activePrimary==al){
  if(a->online&&!a->fault)ApplyScanout(a,nullptr,false);
  SetActivePrimary(a,nullptr);
 }
 if(a->online&&!a->fault){
  if(al->resId){
   Pair unref{{0x102,0,0,1},al->resId,0};Transfer(a,&unref,sizeof unref,0x1100);
  }
  if(al->hostBoId)BoFree(a,al->hostBoId);
 }
 al->resId=0;al->hostBoId=0;al->gpuVa=0;
}
bool FlushScanout(Adapter*a,u32 resId,u32 x,u32 y,u32 w,u32 h){
 if(!a->online||a->fault||!resId||!w||!h)return false;
 ResourceFlush rf{{0x104,0,0,0},{x,y,w,h},resId,0};
 return Transfer(a,&rf,sizeof rf,0x1100);
}
static bool ApplyScanoutRaw(Adapter*a,u32 resId,u32 w,u32 h,u32 stride,u32 fmt,bool visible){
 if(!a->online||a->fault)return false;
 SetScanoutBlob ss{};
 ss.h.type=0x10d;
 if(!visible||!resId||!w||!h){
  ss.scanout=0;ss.res=0;
  return Transfer(a,&ss,sizeof ss,0x1100);
 }
 ss.r={0,0,w,h};
 ss.scanout=0;ss.res=resId;
 ss.width=w;ss.height=h;
 ss.format=fmt;
 ss.strides[0]=stride;
 ss.offsets[0]=0;
 if(!Transfer(a,&ss,sizeof ss,0x1100))return false;
 return FlushScanout(a,resId,0,0,w,h);
}
bool EnsureScanout(Adapter*a,VkbAlloc* al){
 if(!a||!a->online||a->fault||!al||!al->primary||!al->dxgiFormat)return false;
 if(al->resId)return true;
 // Adapter-owned standard primary surfaces can survive D3->D0 or TDR reset; re-create host scanout lazily.
 return !al->ownerDev&&CreateDmaHeapScanout(a,al);
}
bool ApplyScanout(Adapter*a,const VkbAlloc* al,bool visible){
 if(visible&&(!al||!al->resId||!al->width||!al->height))return false;
 if(!visible)return ApplyScanoutRaw(a,0,0,0,0,0,false);
 return ApplyScanoutRaw(a,al->resId,al->width,al->height,al->stride,al->format,true);
}
bool RunScanoutTest(Adapter*a,u32 count,u32* completed,u64* lastVa,u32* lastRes){
 if(!count||count>500||!a->online||a->fault)return false;
 // Test scanouts never replace the selected VidPn primary or its cached ID.
 const VkbAlloc* saved=a->activePrimary;
 u32 done=0;u64 va=0;u32 res=0;
 bool ok=true;
 for(u32 i=0;i<count;i++){
  bool alt=(i&1)!=0;
  VkbAlloc tmp{};
  tmp.primary=true;
  tmp.width=alt?1024u:a->dispW;
  tmp.height=alt?768u:a->dispH;
  tmp.stride=tmp.width*4u;
  tmp.format=kFmtB8G8R8X8;
  tmp.fourcc=kFourccXrgb8888;
  if(!CreateDmaHeapScanout(a,&tmp)){ok=false;break;}
  va=tmp.gpuVa;res=tmp.resId;
  bool step=ApplyScanout(a,&tmp,true);
  ApplyScanout(a,nullptr,false);
  DestroyDmaHeapScanout(a,&tmp);
  if(!step){ok=false;break;}
  done++;
 }
 if(saved&&a->visible&&a->online&&!a->fault){
  if(!ApplyScanout(a,saved,true))ok=false;
 }
 if(completed)*completed=done;
 if(lastVa)*lastVa=va;
 if(lastRes)*lastRes=res;
 return ok;
}
bool RunCursorTest(Adapter*a,u32 count,u32* completed){
 if(!count||count>50000||!a->online||a->fault)return false;
 u32 done=0;
 for(u32 i=0;i<count;i++){
  UpdateCursor c{};
  c.h.type=0x301;
  c.pos={0,i%a->dispW,(i*3)%a->dispH,0};
  if(!TransferCursor(a,&c,sizeof c))break;
  done++;
 }
 if(completed)*completed=done;
 return done==count;
}
static KSYNCHRONIZE_ROUTINE NotifyVsyncRoutine;
_Use_decl_annotations_
static BOOLEAN NotifyVsyncRoutine(PVOID param){
 if(!param)return FALSE;
 auto* a=(Adapter*)param;
 if(InterlockedCompareExchange(&a->vsyncEnabled,0,0)){
  DXGKARGCB_NOTIFY_INTERRUPT_DATA d{};
  d.InterruptType=DXGK_INTERRUPT_CRTC_VSYNC;
  d.CrtcVsync.VidPnTargetId=0;
  a->dx.DxgkCbNotifyInterrupt(a->dx.DeviceHandle,&d);
  a->dx.DxgkCbQueueDpc(a->dx.DeviceHandle);
 }
 return TRUE;
}
void NotifyVsync(Adapter*a){
 if(a->online&&InterlockedCompareExchange(&a->vsyncEnabled,0,0)){
  BOOLEAN ret=FALSE;
  a->dx.DxgkCbSynchronizeExecution(a->dx.DeviceHandle,NotifyVsyncRoutine,a,0,&ret);
 }
}
static KSTART_ROUTINE WorkerMain;
_Use_decl_annotations_
static VOID WorkerMain(PVOID ctx){
 auto* a=(Adapter*)ctx;
 for(;;){
  KeWaitForSingleObject(&a->flipEvent,Executive,KernelMode,FALSE,nullptr);
  if(InterlockedCompareExchange(&a->workerStop,0,0))break;
  bool shown=false;
  {
   DeviceLock guard(a);
   if(!a->online||a->fault)continue;
   // Serialize dequeue with passive flips so an older token cannot win.
   auto token=InterlockedExchangePointer(&a->pendingFlip,nullptr);
   if(!token)continue;
   auto al=Allocation(a,token);
   if(!EnsureScanout(a,al))continue;
   if(a->visible)shown=ApplyScanout(a,al,true);
   if(!a->visible||shown)SetActivePrimary(a,al);
  }
  if(shown)NotifyVsync(a);
 }
 KeSetEvent(&a->workerExited,IO_NO_INCREMENT,FALSE);
 PsTerminateSystemThread(STATUS_SUCCESS);
}
NTSTATUS StartWorker(Adapter*a){
 if(a->workerObj)return STATUS_SUCCESS;
 InterlockedExchange(&a->workerStop,0);
 KeClearEvent(&a->flipEvent);
 KeInitializeEvent(&a->workerExited,NotificationEvent,FALSE);
 HANDLE hThread=nullptr;
 auto s=PsCreateSystemThread(&hThread,THREAD_ALL_ACCESS,nullptr,nullptr,nullptr,WorkerMain,a);
 if(!NT_SUCCESS(s))return s;
 s=ObReferenceObjectByHandle(hThread,THREAD_ALL_ACCESS,*PsThreadType,KernelMode,&a->workerObj,nullptr);
 if(!NT_SUCCESS(s)){
  InterlockedExchange(&a->workerStop,1);
  KeSetEvent(&a->flipEvent,IO_NO_INCREMENT,FALSE);
  KeWaitForSingleObject(&a->workerExited,Executive,KernelMode,FALSE,nullptr);
 }
 ZwClose(hThread);
 return s;
}
void StopWorker(Adapter*a){
 if(!a->workerObj)return;
 InterlockedExchange(&a->workerStop,1);
 KeSetEvent(&a->flipEvent,IO_NO_INCREMENT,FALSE);
 KeWaitForSingleObject(a->workerObj,Executive,KernelMode,FALSE,nullptr);
 ObDereferenceObject(a->workerObj);
 a->workerObj=nullptr;
}
void SignalFlip(Adapter*a,HANDLE id){
 InterlockedExchangePointer(&a->pendingFlip,id);
 KIRQL irql=KeGetCurrentIrql();
 if(irql<=DISPATCH_LEVEL){
  KeSetEvent(&a->flipEvent,IO_NO_INCREMENT,FALSE);
 }else{
  InterlockedExchange(&a->flipPending,1);
  a->dx.DxgkCbQueueDpc(a->dx.DeviceHandle);
 }
}
