#include "vkb.h"
#include "phase2.h"
static NTSTATUS Escape(HANDLE ctx,const DXGKARG_ESCAPE* e){
 if(KeGetCurrentIrql()!=PASSIVE_LEVEL||!e||e->PrivateDriverDataSize<sizeof(VkbHeader)||!e->pPrivateDriverData)return STATUS_INVALID_PARAMETER;
 auto a=(Adapter*)ctx;
 AdapterPin lifetime(a);if(!lifetime.a)return STATUS_DELETE_PENDING;
 auto p=(Packet*)e->pPrivateDriverData;
 if(((VkbHeader*)p)->op>=VKB_ESC_CTX_INIT)return Phase2(a,e);
 if(e->PrivateDriverDataSize!=sizeof(Packet))return STATUS_INVALID_PARAMETER;
 Packet request=*p;
 auto h=request.h;
 if(h.size!=sizeof request||h.major!=1||h.minor||h.flags||h.op<VKB_ESC_QUERY_INFO||h.op>VKB_ESC_CURSOR_TEST)return STATUS_INVALID_PARAMETER;
 if(h.op!=VKB_ESC_QUERY_INFO&&!SeSinglePrivilegeCheck(RtlConvertLongToLuid(SE_DEBUG_PRIVILEGE),UserMode))return STATUS_PRIVILEGE_NOT_HELD;
 KeWaitForSingleObject(&a->lock,Executive,KernelMode,FALSE,nullptr);
 if(h.op==VKB_ESC_QUERY_INFO){
  TraceReg(L"TraceOnline",ReadNoFence(&a->online));
  TraceReg(L"TraceBar4Bytes",a->bars[2].size);
  TraceReg(L"TraceLinearBytes",static_cast<ULONG>(ArenaBytes(a)));
  TraceReg(L"TraceFault",ReadNoFence(&a->fault));
  TraceReg(L"TraceControlRekicks",ReadNoFence(&a->controlRekicks));
  TraceReg(L"TraceControlRecoveries",ReadNoFence(&a->controlRecoveries));
  TraceReg(L"TraceStops",a->stops);
  TraceReg(L"TraceVisible",a->visible?1u:0u);
  TraceReg(L"TraceCommits",ReadNoFence(&a->commits));
  TraceReg(L"TraceCommitPrimaries",ReadNoFence(&a->commitPrimaries));
  TraceReg(L"TraceShowCalls",ReadNoFence(&a->showCalls));
  TraceReg(L"TraceHideCalls",ReadNoFence(&a->hideCalls));
  TraceReg(L"TraceAddresses",ReadNoFence(&a->addressCalls));
  TraceReg(L"TraceSelections",a->selections);
  TraceReg(L"TraceFreedPrimary",a->freedPrimary);
  TraceReg(L"TraceFailedFlips",a->failedFlips);
  TraceReg(L"TraceNonzeroAddresses",ReadNoFence(&a->nonzeroAddresses));
  TraceReg(L"TracePresents",ReadNoFence(&a->presents));
  TraceReg(L"TraceBlts",ReadNoFence(&a->blts));
  TraceReg(L"TraceFlipsRequested",ReadNoFence(&a->flipsRequested));
  TraceReg(L"TracePresentErrors",ReadNoFence(&a->presentErrors));
  TraceReg(L"TraceRejectedImages",a->rejectedImages);
  TraceReg(L"TraceRejectedFormat",a->rejectedFormat);
  TraceReg(L"TracePrimaryQueries",a->primaryQueries);
  TraceReg(L"TraceSurfaceErrors",a->surfaceErrors);
  TraceReg(L"TraceLastSurfaceError",a->lastSurfaceError);
  TraceReg(L"TraceStandardPrimaries",a->standardPrimaries);
  TraceReg(L"TraceClientPrimaries",a->clientPrimaries);
  TraceReg(L"TraceAddressedVsync",ReadNoFence(&a->addressedVsync));
  TraceReg(L"TraceVsync",ReadNoFence(&a->vsyncCalls));
  TraceReg(L"TraceVsyncEnabled",ReadNoFence(&a->vsyncEnabled));
  TraceReg(L"TraceLastResource",ReadNoFence(&a->nextResId));
 }
 NTSTATUS s=STATUS_SUCCESS;
 if(!a->online||a->fault)s=STATUS_DEVICE_NOT_READY;
 else{
  *p=a->info;p->h=h;p->count=request.count;p->completed=0;
  if(h.op==VKB_ESC_RUN_NOP_BENCH){
   if(!p->count||p->count>100000)s=STATUS_INVALID_PARAMETER;
   else while(p->completed<p->count){
    if(!Nop(a)){s=STATUS_IO_DEVICE_ERROR;break;}
    p->completed++;
   }
  }else if(h.op==VKB_ESC_PROBE_ARENA){
   if(!Probe(a))s=STATUS_DEVICE_DATA_ERROR;
  }else if(h.op==VKB_ESC_SCANOUT_TEST){
   if(!p->count||p->count>500)s=STATUS_INVALID_PARAMETER;
   else if(!RunScanoutTest(a,p->count,&p->completed,&p->scanoutVa,&p->scanoutResId))s=STATUS_IO_DEVICE_ERROR;
  }else if(h.op==VKB_ESC_CURSOR_TEST){
   if(!p->count||p->count>50000)s=STATUS_INVALID_PARAMETER;
   else if(!RunCursorTest(a,p->count,&p->completed))s=STATUS_IO_DEVICE_ERROR;
  }
 }
 KeReleaseMutex(&a->lock,FALSE);return s;
}
void InstallEscape(DRIVER_INITIALIZATION_DATA& d){d.DxgkDdiEscape=Escape;}
