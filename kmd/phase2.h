#pragma once
#include "vkb.h"
template<class T> static void Snapshot(VkbDevice*d,T*p){
 auto sh=(volatile Shared*)d->shmemVa;
 p->shmemSeq=sh->seq;KeMemoryBarrier();
 p->status=sh->status;
 for(int i=0;i<64;i++)p->queueSeqno[i]=sh->queue_seqno[i];
}
static NTSTATUS Phase2(Adapter*a,const DXGKARG_ESCAPE*e){
 auto h=(VkbHeader*)e->pPrivateDriverData;
 if(!e->hDevice||h->size!=e->PrivateDriverDataSize||h->major!=1||h->minor||h->flags)return STATUS_INVALID_PARAMETER;
 const u64 start=KeQueryInterruptTime();
 u32 expected=0;
 for(;;){
  {
   DeviceLock guard(a);
   auto d=FindDevice(a,e->hDevice,0);
   if(!d)return STATUS_INVALID_HANDLE;
   if(!a->online||a->fault)return STATUS_DEVICE_NOT_READY;
   if(h->op==VKB_ESC_CTX_INIT&&h->size==sizeof(VkbCtxInitPkt)){
    RtlZeroMemory(h+1,h->size-sizeof(*h));
    return InitHost(d,(VkbCtxInitPkt*)h)?STATUS_SUCCESS:STATUS_DEVICE_CONFIGURATION_ERROR;
   }
   if(!d->ctxReady||(expected&&d->ctxId!=expected))return STATUS_DEVICE_NOT_READY;
   expected=d->ctxId;
   if(h->op==VKB_ESC_SURFACE_QUERY&&h->size==sizeof(VkbSurfacePkt)){
    auto surface=reinterpret_cast<VkbSurfacePkt*>(h);
    const auto status=QuerySurface(d,surface);
    if(!NT_SUCCESS(status)){++a->surfaceErrors;a->lastSurfaceError=static_cast<ULONG>(status);}
    else if(surface->primary)++a->primaryQueries;
    return status;
   }
   if(h->op==VKB_ESC_BO_QUERY&&h->size==sizeof(VkbBoQueryPkt))
    return QueryBo(d,(VkbBoQueryPkt*)h);
   if(h->op==VKB_ESC_CCMD_SUBMIT&&h->size==sizeof(VkbCcmdSubmitPkt)){
    auto p=(VkbCcmdSubmitPkt*)h;
    if(p->flags&~VKB_SUBMIT_SYNC_RSP||p->rspLen>kMaxResponse)return STATUS_INVALID_PARAMETER;
    RtlZeroMemory(p->rspData,sizeof p->rspData);
    if(!Send(d,p->reqData,p->reqLen,p->rspData,p->rspLen,p->rspOff))return STATUS_IO_DEVICE_ERROR;
    Snapshot(d,p);return STATUS_SUCCESS;
   }
   if(h->op!=VKB_ESC_SHMEM_POLL||h->size!=sizeof(VkbShmemPollPkt))return STATUS_INVALID_PARAMETER;
   auto p=(VkbShmemPollPkt*)h;
   if(p->timeoutMs>5000||(p->waitSlot>=64&&p->waitSlot!=VKB_POLL_SNAPSHOT))return STATUS_INVALID_PARAMETER;
   Snapshot(d,p);
   if(p->status||p->waitSlot==VKB_POLL_SNAPSHOT||p->queueSeqno[p->waitSlot]>=p->waitTarget)return STATUS_SUCCESS;
   if(KeQueryInterruptTime()-start>=u64(p->timeoutMs)*10000)return STATUS_IO_TIMEOUT;
  }
  LARGE_INTEGER delay;delay.QuadPart=-10000;
  KeDelayExecutionThread(KernelMode,FALSE,&delay);
 }
}
