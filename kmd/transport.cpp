#include "vkb.h"
struct Desc { u64 pa; u32 bytes; USHORT flags,next; };
static u64 Phys(PUCHAR p){return MmGetPhysicalAddress(p).QuadPart;}
// Called by Init and Shutdown with the device offline and the device
// mutex held. A missing BAR after teardown is not a reset acknowledgement.
bool Reset(Adapter*a){
 if(!a->common)return !a->resetPending;
 a->resetPending=true;
 WRITE_REGISTER_UCHAR(a->common+20,0);
 const u64 start=KeQueryInterruptTime();
 LARGE_INTEGER delay{};
 delay.QuadPart=-10000; // 1 ms, subject to the Windows timer tick
 for(int i=0;;++i){
  if(!READ_REGISTER_UCHAR(a->common+20)){
   a->resetPending=false;
   return true;
  }
  // Let a delayed host bottom half run instead of spinning for 10 ms.
  if(KeQueryInterruptTime()-start>=1000000ULL)return false;
  if(i<5)KeStallExecutionProcessor(10);
  else KeDelayExecutionThread(KernelMode,FALSE,&delay);
 }
}
static void ReleaseQueues(Adapter*a){
 for(auto& q:a->q){
  if(q.data)MmFreeContiguousMemory(q.data);
  RtlZeroMemory(&q,sizeof q);
 }
}
NTSTATUS Init(Adapter*a){
 auto c=a->common;auto fail=STATUS_DEVICE_CONFIGURATION_ERROR;
 if(!Reset(a))return STATUS_IO_TIMEOUT;
 // A previous failed stop kept the rings pinned. The old DPCs have
 // already been flushed and the device has now relinquished ownership.
 ReleaseQueues(a);
 WRITE_REGISTER_UCHAR(c+20,3);
 for(ULONG i=0;i<2;i++){
  ULONG bits=i?1:0x19;
  Write32(c,i);
  if((READ_REGISTER_ULONG((PULONG)(c+4))&bits)!=bits)return fail;
  Write32(c+8,i);Write32(c+12,bits);
 }
 WRITE_REGISTER_UCHAR(c+20,11);
 if(READ_REGISTER_UCHAR(c+20)!=11||Read16(c+18)<2)return fail;
 Write16(c+16,0);if(Read16(c+16))return fail;
 for(USHORT i=0;i<2;i++){
  Write16(c+22,i);auto& q=a->q[i];
  q.n=Read16(c+24);
  if(q.n<2||q.n>256||(q.n&(q.n-1))||Read16(c+28))return fail;
  a->info.queues[i]=q.n;
  u64 offset=u64(Read16(c+30))*a->stride;
  if(offset>a->notifySize-2||offset%2)return fail;
  q.notify=ULONG(offset);
  Write16(c+26,0);if(Read16(c+26))return fail;
  PHYSICAL_ADDRESS hi;hi.QuadPart=MAXLONGLONG;
  const ULONG bytes=20480u+(i==1&&a->cursorEnabled?cursorBytes:0u);
  q.data=(PUCHAR)MmAllocateContiguousMemory(bytes,hi);
  if(!q.data)return STATUS_INSUFFICIENT_RESOURCES;
  RtlZeroMemory(q.data,bytes);
  KeInitializeEvent(&q.done,NotificationEvent,FALSE);
  for(int j=0;j<3;j++){
   u64 pa=Phys(q.data+4096*j);
   Write32(c+32+j*8,ULONG(pa));Write32(c+36+j*8,ULONG(pa>>32));
  }
  Write16(c+28,1);
 }
 WRITE_REGISTER_UCHAR(c+20,15);
 return Open(a)?STATUS_SUCCESS:STATUS_DEVICE_PROTOCOL_ERROR;
}
bool Shutdown(Adapter*a){
 if(a->context&&!a->fault)Close(a);
 {
  KIRQL old;
  KeAcquireSpinLock(&a->fenceLock,&old);
  InterlockedExchange(&a->online,0);
  KeReleaseSpinLock(&a->fenceLock,old);
 }
 bool safe=Reset(a);
 KeRemoveQueueDpc(&a->fenceDpc);
 KeFlushQueuedDpcs();
 {
  KIRQL old;
  KeAcquireSpinLock(&a->fenceLock,&old);
  a->fences.clear();
  InterlockedExchange(&a->lastSubmittedFence,ReadNoFence(&a->lastCompletedFence));
  KeReleaseSpinLock(&a->fenceLock,old);
 }
 // Without acknowledgement the device may still DMA into these pages.
 // Keep them pinned even across repeated stops until a verified reset.
 if(safe)ReleaseQueues(a);
 else InterlockedExchange(&a->fault,1);
 for(auto& b:a->bars)if(b.va){a->dx.DxgkCbUnmapMemory(a->dx.DeviceHandle,b.va);b.va=nullptr;}
 a->cursorId=0;a->cursorVisible=a->cursorReady=false;
 a->common=nullptr;a->context=a->blob=false;SetActivePrimary(a,nullptr);a->flips.clear();a->flipPending=0;
 return safe;
}
void Drain(Adapter*a,Queue&q){
 if(!q.data||InterlockedCompareExchange(&q.active,2,1)!=1)return;
 auto used=q.data+8192;
 auto idx=*(volatile USHORT*)(used+2);
 if(idx==q.used){InterlockedExchange(&q.active,1);return;}
 KeMemoryBarrier();
 auto e=(ULONG*)(used+4+8*(q.used%q.n));
 // A control completion must contain a response header. The cursor
 // queue has no writable descriptor and normally returns zero bytes.
 if(USHORT(idx-q.used)!=1||e[0]||e[1]>4096||
    (&q==&a->q[0]&&e[1]<sizeof(Header)))InterlockedExchange(&a->fault,1);
 q.length=e[1];q.used=idx;
 InterlockedExchange(&q.active,0);
 KeSetEvent(&q.done,0,FALSE);
}
// Interrupt time is in 100 ns units. A 1 ms wait can take a full timer tick.
static bool WaitForCompletion(Adapter* a,Queue& q,u64 timeout,bool* late=nullptr){
 const u64 start=KeQueryInterruptTime();
 bool notifiedAgain=false,recovering=false;
 LARGE_INTEGER delay,zero{};delay.QuadPart=-10000;
 // ResetFromTimeout sets fault before Stop joins the display worker.
 // Leave the descriptor owned by the device until Shutdown resets it.
 if(ReadNoFence(&a->fault))return false;
 do{
  if(!a->online)Drain(a,q);
  auto st=KeWaitForSingleObject(&q.done,Executive,KernelMode,FALSE,&delay);
  if(st!=STATUS_SUCCESS){
   Drain(a,q);
   st=KeWaitForSingleObject(&q.done,Executive,KernelMode,FALSE,&zero);
  }
  if(st==STATUS_SUCCESS){
   if(late)*late=recovering;
   return true;
  }
  if(ReadNoFence(&a->fault))return false;
  const u64 elapsed=KeQueryInterruptTime()-start;
  const bool expired=elapsed>=timeout;
  if(recovering){
   if(elapsed-timeout>=2500000ULL||!ReadNoFence(&a->online))return false;
   continue;
  }
  if(!expired&&(notifiedAgain||elapsed<10000000ULL))continue;
  // Only ring the original descriptor. Never replay a BO/CSF command.
  // At expiry allow 250 ms for a late completion (including a racing DPC).
  const bool live=&q==&a->q[0]&&ReadNoFence(&a->online)&&!ReadNoFence(&a->fault);
  if(expired){
   if(!live||elapsed-timeout>=2500000ULL)return false;
   recovering=true;
  }
  if(live&&ReadNoFence(&q.active)==1){
   notifiedAgain=true;
   InterlockedIncrement(&a->controlRekicks);
   Write16(a->notify+q.notify,0);
  }
 }while(true);
}
bool Transfer(Adapter*a,void* req,ULONG bytes,u32 expect){
 auto& q=a->q[0];if(a->fault||!q.data||!req||bytes<sizeof(Header)||bytes>4096)return false;
 auto p=q.data;auto h=(Header*)req;
 const u32 context=h->ctx;
 const u64 submitted=++a->issued;
 h->flags=1;h->fence=submitted;
 RtlCopyMemory(p+12288,req,bytes);RtlZeroMemory(p+16384,4096);
 auto d=(Desc*)p;
 d[0]={Phys(p+12288),bytes,1,1};d[1]={Phys(p+16384),4096,2,0};
 KeClearEvent(&q.done);InterlockedExchange(&q.active,1);
 *(USHORT*)(p+4100+2*(q.avail%q.n))=0;
 KeMemoryBarrier();*(volatile USHORT*)(p+4098)=++q.avail;KeMemoryBarrier();
 Write16(a->notify+q.notify,0);
 // 15 s wall-clock budget avoids false faults under 8-vCPU boot/kbase free spikes.
 bool late=false;
 if(WaitForCompletion(a,q,150000000ULL,&late)){
  auto rsp=reinterpret_cast<const Header*>(p+16384);
  if(a->fault)return false;
  // A stale completion cannot retire this descriptor. Stop before a
  // subsequent submission could reuse its request and response buffers.
  if(q.length<sizeof(Header)||!(rsp->flags&1u)||rsp->fence!=submitted||rsp->ctx!=context){
   InterlockedExchange(&a->fault,1);
   return false;
  }
  // A matched device error retires its fence but is not a recovery.
  if(!VkbRetirePrefix(a,submitted)||rsp->type!=expect)return false;
  if(late)InterlockedIncrement(&a->controlRecoveries);
  return true;
 }
 // A reset already in progress is not a new timeout. Do not delay it
 // with synchronous registry writes while holding the device lock.
 if(InterlockedExchange(&a->fault,1))return false;
 if(KeGetCurrentIrql()==PASSIVE_LEVEL){
  ULONG tType=h->type,tCtx=h->ctx,tAvail=q.avail,tUsed=q.used;
  ULONG tRingUsed=*(volatile USHORT*)(p+8194);
  // Snapshot the submitted copy, not caller memory. Only read CSF fields
  // when both the transport buffer and the embedded command cover them.
  ULONG tCmd=0xffffffffu,flags=0xffffffffu,entries=0;
  if(h->type==0x207&&bytes>=sizeof(Pair)+sizeof(Cmd)){
   const auto* command=reinterpret_cast<const Cmd*>(p+12288+sizeof(Pair));
   tCmd=command->cmd;
   if(tCmd==14&&command->len>=sizeof(Cmd)+2*sizeof(ULONG)&&
      command->len<=bytes-sizeof(Pair)){
    RtlCopyMemory(&flags,command+1,sizeof(flags));
    RtlCopyMemory(&entries,reinterpret_cast<const UCHAR*>(command+1)+sizeof(flags),sizeof(entries));
   }
  }
  TraceReg(L"LastTimeoutSubmitFlags",flags);
  TraceReg(L"LastTimeoutSubmitEntries",entries);
  RtlWriteRegistryValue(RTL_REGISTRY_SERVICES,L"vkbase\\Parameters",L"LastTimeoutType",REG_DWORD,&tType,sizeof(tType));
  RtlWriteRegistryValue(RTL_REGISTRY_SERVICES,L"vkbase\\Parameters",L"LastTimeoutCtx",REG_DWORD,&tCtx,sizeof(tCtx));
  RtlWriteRegistryValue(RTL_REGISTRY_SERVICES,L"vkbase\\Parameters",L"LastTimeoutCmd",REG_DWORD,&tCmd,sizeof(tCmd));
  RtlWriteRegistryValue(RTL_REGISTRY_SERVICES,L"vkbase\\Parameters",L"LastTimeoutAvail",REG_DWORD,&tAvail,sizeof(tAvail));
  RtlWriteRegistryValue(RTL_REGISTRY_SERVICES,L"vkbase\\Parameters",L"LastTimeoutUsed",REG_DWORD,&tUsed,sizeof(tUsed));
  RtlWriteRegistryValue(RTL_REGISTRY_SERVICES,L"vkbase\\Parameters",L"LastTimeoutRingUsed",REG_DWORD,&tRingUsed,sizeof(tRingUsed));
 }
 return false;
}
bool TransferCursor(Adapter*a,void* req,ULONG bytes){
 auto& q=a->q[1];if(a->fault||!q.data||!req||bytes<sizeof(Header)||bytes>4096)return false;
 auto p=q.data;
 RtlCopyMemory(p+12288,req,bytes);
 auto d=(Desc*)p;
 d[0]={Phys(p+12288),bytes,0,0};
 KeClearEvent(&q.done);InterlockedExchange(&q.active,1);
 *(USHORT*)(p+4100+2*(q.avail%q.n))=0;
 KeMemoryBarrier();*(volatile USHORT*)(p+4098)=++q.avail;KeMemoryBarrier();
 Write16(a->notify+q.notify,1);
 if(WaitForCompletion(a,q,50000000ULL))return !a->fault;
 InterlockedExchange(&a->fault,1);return false;
}
