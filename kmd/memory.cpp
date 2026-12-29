#include "vkb.h"
static NTSTATUS Escape(HANDLE ctx,const DXGKARG_ESCAPE* e){
 if(KeGetCurrentIrql()!=PASSIVE_LEVEL||!e||e->PrivateDriverDataSize!=sizeof(Packet)||!e->pPrivateDriverData)return STATUS_INVALID_PARAMETER;
 auto a=(Adapter*)ctx;
 auto p=(Packet*)e->pPrivateDriverData;
 Packet request=*p;
 auto h=request.h;
 if(h.size!=sizeof request||h.major!=1||h.minor||h.flags||h.op<1||h.op>3)return STATUS_INVALID_PARAMETER;
 if(h.op!=1&&!SeSinglePrivilegeCheck(RtlConvertLongToLuid(SE_DEBUG_PRIVILEGE),UserMode))return STATUS_PRIVILEGE_NOT_HELD;
 KeWaitForSingleObject(&a->lock,Executive,KernelMode,FALSE,nullptr);
 NTSTATUS s=STATUS_SUCCESS;
 if(!a->online||a->fault)s=STATUS_DEVICE_NOT_READY;
 else{
  *p=a->info;p->h=h;p->count=request.count;
  if(h.op==2){
   if(!p->count||p->count>100000)s=STATUS_INVALID_PARAMETER;
   else while(p->completed<p->count){
    if(!Nop(a)){s=STATUS_IO_DEVICE_ERROR;break;}
    p->completed++;
   }
  }else if(h.op==3&&!Probe(a))s=STATUS_DEVICE_DATA_ERROR;
 }
 KeReleaseMutex(&a->lock,FALSE);return s;
}
void InstallEscape(DRIVER_INITIALIZATION_DATA& d){d.DxgkDdiEscape=Escape;}
