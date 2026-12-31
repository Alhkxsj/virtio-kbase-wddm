#include "vkb.h"
static BOOLEAN Isr(PVOID ctx,ULONG msg){
 auto a=(Adapter*)ctx;
 if(msg||!a->online)return FALSE;
 if(!InterlockedExchange(&a->pending,1))a->dx.DxgkCbQueueDpc(a->dx.DeviceHandle);
 return TRUE;
}
static void Dpc(PVOID ctx){
 auto a=(Adapter*)ctx;
 do{
  InterlockedExchange(&a->pending,0);
  if(!a->online)break;
  for(auto& q:a->q)Drain(a,q);
  ULONG events=READ_REGISTER_ULONG((PULONG)a->config);
  if(events)Write32(a->config+4,events);
  if(InterlockedExchange(&a->flipPending,0)){
   KeSetEvent(&a->flipEvent,IO_NO_INCREMENT,FALSE);
  }
  // Split avail.flags stays zero. Recheck both rings before leaving.
  KeMemoryBarrier();
  for(auto& q:a->q)Drain(a,q);
  // A DIRQL display wake can coalesce with this DPC without setting
  // the queue IRQ bit. Recheck both before leaving the worker asleep.
 }while(a->pending||a->flipPending);
 a->dx.DxgkCbNotifyDpc(a->dx.DeviceHandle);
}
void InstallIrq(DRIVER_INITIALIZATION_DATA& d){
 d.DxgkDdiInterruptRoutine=Isr;d.DxgkDdiDpcRoutine=Dpc;
}
