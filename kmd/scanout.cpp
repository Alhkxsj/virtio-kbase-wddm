#include "vkb.h"
#include "dma_reply.h"
static bool BoFree(Adapter*,u32);
static bool BoAllocDmaHeap(Adapter*a,u64 size,u32* outBoId,u64* outGpuVa){
 auto p=a->bars[2].va;
 auto shared=(volatile Shared*)p;
 if(shared->offset!=sizeof(Shared))return false;
 auto rsp=(volatile BoAllocRsp*)(p+sizeof(Shared));
 rsp->len=sizeof(BoAllocRsp);rsp->ret=-1;rsp->bo_id=0;rsp->gpu_va=0;rsp->size=0;
 SubmitBoAlloc cmd{};
 cmd.prefix.h.type=0x207;cmd.prefix.h.ctx=1;cmd.prefix.a=sizeof(BoAllocReq);
 cmd.request={{5,sizeof(BoAllocReq),++a->seq,0},size,kBoFlagScanoutDmaHeap,0};
 KeMemoryBarrier();
 if(!Transfer(a,&cmd,sizeof cmd,0x1100))return false;
 KeMemoryBarrier();
 if(shared->seq!=a->seq)return false;
 const BoAllocRsp reply{rsp->len,rsp->ret,rsp->bo_id,0,rsp->gpu_va,rsp->size};
 if(!AcceptDmaReply(reply,size,[a](u32 id){BoFree(a,id);}))return false;
 *outBoId=reply.bo_id;*outGpuVa=reply.gpu_va;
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
 if(shared->offset!=sizeof(Shared))return false;
 auto rsp=(volatile ScanoutBindRsp*)(p+sizeof(Shared));
 rsp->len=sizeof(ScanoutBindRsp);rsp->ret=-1;
 SubmitScanoutBind cmd{};
 cmd.prefix.h.type=0x207;cmd.prefix.h.ctx=1;cmd.prefix.a=sizeof(ScanoutBindReq);
 cmd.request={{17,sizeof(ScanoutBindReq),++a->seq,0},boId,resId,w,h,stride,fourcc,0};
 KeMemoryBarrier();
 if(!Transfer(a,&cmd,sizeof cmd,0x1100))return false;
 KeMemoryBarrier();
 return shared->seq==a->seq&&rsp->len==sizeof *rsp&&rsp->ret==0;
}
static bool AllocateScanout(Adapter*a,VkbAlloc* al){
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
 return true;
}
bool CreateDmaHeapScanout(Adapter*a,VkbAlloc* al){
 if(!AllocateScanout(a,al))return false;
 a->info.scanoutVa=al->gpuVa;WriteUInt32NoFence(&a->info.scanoutResId,al->resId);
 return true;
}
bool DestroyDmaHeapScanout(Adapter*a,VkbAlloc* al){
 if(!al)return true;
 bool ok=true;
 if(al->resId&&ReadUInt32NoFence(&a->info.scanoutResId)==al->resId){
  WriteUInt32NoFence(&a->info.scanoutResId,0);
  a->info.scanoutVa=0;
 }
 if(a->activePrimary==al){
  if(a->online&&!a->fault)ok=ApplyScanout(a,nullptr,false);
  SetActivePrimary(a,nullptr);
 }
 if(a->online&&!a->fault){
  if(al->resId){
   Pair unref{{0x102,0,0,1},al->resId,0};
   if(!Transfer(a,&unref,sizeof unref,0x1100))ok=false;
  }
  if(al->hostBoId&&!BoFree(a,al->hostBoId))ok=false;
 }
 al->resId=0;al->hostBoId=0;al->gpuVa=0;
 return ok;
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
 // All primaries are dma-heap blobs. Kbase SET_SCANOUT_BLOB attaches the
 // producer fence and signals AGL even when reselecting the same buffer.
 return Transfer(a,&ss,sizeof ss,0x1100);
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
#include "scanout_sequence.h"
bool SetScanoutVisibility(Adapter*a,bool visible){return ChangeVisibility(a,visible);}
bool RunScanoutTest(Adapter*a,u32 count,u32* completed,u64* lastVa,u32* lastRes){
 return TestScanoutSequence(a,count,completed,lastVa,lastRes);
}
bool RunCursorTest(Adapter*a,u32 count,u32* completed){
 if(a->cursorEnabled&&a->cursorVisible)return false;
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
  InterlockedIncrement(&a->vsyncCalls);
  d.InterruptType=DXGK_INTERRUPT_CRTC_VSYNC;
  d.CrtcVsync.VidPnTargetId=0;
  d.CrtcVsync.PhysicalAddress.QuadPart=InterlockedCompareExchange64(&a->displayAddress,0,0);
  if(d.CrtcVsync.PhysicalAddress.QuadPart)InterlockedIncrement(&a->addressedVsync);
  a->dx.DxgkCbNotifyInterrupt(a->dx.DeviceHandle,&d);
  a->dx.DxgkCbQueueDpc(a->dx.DeviceHandle);
 }
 return TRUE;
}
static void NotifyVsync(Adapter*a){
 if(a->online&&InterlockedCompareExchange(&a->vsyncEnabled,0,0)){
  BOOLEAN ret=FALSE;
  a->dx.DxgkCbSynchronizeExecution(a->dx.DeviceHandle,NotifyVsyncRoutine,a,0,&ret);
 }
}
static void ApplyPendingFlip(Adapter* a){
 if(!InterlockedCompareExchangePointer(&a->flips.pending,nullptr,nullptr))return;
 DeviceLock guard(a);
 if(!a->online||a->fault)return;
 // Serialize dequeue with passive flips so an older token cannot win.
 HANDLE token;LONGLONG address;
 if(!a->flips.take(token,address))return;
 // Closed allocations have unique, non-reused tokens, never pool pointers.
 auto al=Allocation(a,token);
 if(!al)return;
 if(EnsureScanout(a,al)&&(!a->visible||ApplyScanout(a,al,true)))SetActivePrimary(a,al,address);
 else ++a->failedFlips;
}
static u64 DisplayTime(){
 ULONGLONG counter;
 return KeQueryInterruptTimePrecise(&counter);
}
static KSTART_ROUTINE WorkerMain;
_Use_decl_annotations_
static VOID WorkerMain(PVOID ctx){
 auto* a=(Adapter*)ctx;
 // Match GetScanLine's clock. Ordinary dispatcher timeouts can slip by
 // a system tick, nearly a whole refresh at 60 Hz.
 auto timer=ExAllocateTimer(nullptr,nullptr,EX_TIMER_HIGH_RESOLUTION);
 PVOID objects[]={&a->flipEvent,timer};
 u64 next=0;
 for(;;){
  if(!ReadNoFence(&a->vsyncEnabled)){
   if(next&&timer)ExCancelTimer(timer,nullptr);
   next=0;
   KeWaitForSingleObject(&a->flipEvent,Executive,KernelMode,FALSE,nullptr);
  }else{
   const u64 now=DisplayTime();
   if(!next)next=now+UntilBlank(now,ReadUInt32NoFence(&a->dispH));
   // High-resolution timers accept strictly negative relative times.
   if(timer&&next>now){
    ExSetTimer(timer,-static_cast<LONGLONG>(next-now),0,nullptr);
    KeWaitForMultipleObjects(2,objects,WaitAny,Executive,KernelMode,FALSE,nullptr,nullptr);
   }else{
    LARGE_INTEGER delay{};
    delay.QuadPart=now>=next?0:-static_cast<LONGLONG>(next-now);
    KeWaitForSingleObject(&a->flipEvent,Executive,KernelMode,FALSE,&delay);
   }
  }
  if(InterlockedCompareExchange(&a->workerStop,0,0))break;
  ApplyPendingFlip(a);
  // A flip can wake us before the deadline. Keep the original deadline
  // across wakeups and coalesce missed frames after a slow host transfer.
  if(next&&DisplayTime()>=next){
   NotifyVsync(a);
   next=0;
  }
 }
 if(timer)ExDeleteTimer(timer,TRUE,TRUE,nullptr);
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
bool SignalFlip(Adapter*a,HANDLE id,LONGLONG address){
 if(!a->flips.publish(id,address))return false;
 WakeDisplayWorker(a);
 return true;
}
void WakeDisplayWorker(Adapter*a){
 KIRQL irql=KeGetCurrentIrql();
 if(irql<=DISPATCH_LEVEL){
  KeSetEvent(&a->flipEvent,IO_NO_INCREMENT,FALSE);
 }else{
  InterlockedExchange(&a->flipPending,1);
  a->dx.DxgkCbQueueDpc(a->dx.DeviceHandle);
 }
}
