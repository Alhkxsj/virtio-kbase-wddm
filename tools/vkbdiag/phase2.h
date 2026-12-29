#pragma once
#include <cinttypes>
#include <vector>
#include <winternl.h>
namespace phase2 {
using namespace wire;
using Id=D3DKMT_HANDLE;
struct Failure {const char* step; NTSTATUS code;};
static void Check(NTSTATUS s,const char* step){if(s<0)throw Failure{step,s};}
static void Require(bool b,const char* step){if(!b)throw Failure{step,-1};}
struct Device {
 Id adapter,id;
 VkbCtxInitPkt info{};
 explicit Device(Id a):adapter(a){
  D3DKMT_CREATEDEVICE c{};c.hAdapter=a;
  Check(D3DKMTCreateDevice(&c),"create-device");id=c.hDevice;
 }
 ~Device(){D3DKMT_DESTROYDEVICE x{};x.hDevice=id;const NTSTATUS st=D3DKMTDestroyDevice(&x);(void)st;}
 template<class T> void Escape(u32 op,T& p) const{
  p.h.size=sizeof p;p.h.major=1;p.h.op=op;
  D3DKMT_ESCAPE e{};e.hAdapter=adapter;e.hDevice=id;e.Type=D3DKMT_ESCAPE_DRIVERPRIVATE;
  e.pPrivateDriverData=&p;e.PrivateDriverDataSize=sizeof p;
  Check(D3DKMTEscape(&e),"escape");
 }
 void Init(){
  Escape(VKB_ESC_CTX_INIT,info);
  Require(info.ctxId>=2&&info.gpuId==0xD8300015&&info.arenaGpuVa,"device-properties");
 }
 u32 last=0;
 template<class T> void SubmitCmd(const T& req,void* dst=nullptr,u32 n=0){
  VkbCcmdSubmitPkt p{};p.reqLen=sizeof req;p.rspLen=n;
  p.flags=n?VKB_SUBMIT_SYNC_RSP:0;
  static_assert(sizeof req<=sizeof p.reqData);
  if(n>sizeof p.rspData||(n&&!dst))throw Failure{"response-size",-1};
  memcpy(p.reqData,&req,sizeof req);
  Escape(VKB_ESC_CCMD_SUBMIT,p);
  VkbShmemPollPkt poll{};poll.waitSlot=static_cast<uint32_t>(VKB_POLL_SNAPSHOT);
  Escape(VKB_ESC_SHMEM_POLL,poll);
  Require(!p.status&&!poll.status&&poll.shmemSeq==p.shmemSeq&&p.shmemSeq>last,"sequence");
  last=p.shmemSeq;
  if(n)memcpy(dst,p.rspData,n);
 }
 void Test(){
  SubmitCmd(Cmd{0,16,0,0});
  Reply r{};
  SubmitCmd(Props{{1,24,0,0},0,0xeb},&r,sizeof r);
  Require(!r.ret&&r.va==info.arenaGpuVa,"get-props");
  BoAllocRsp b{};
  SubmitCmd(BoAllocReq{{5,32,0,0},65536,kBoFlagScanoutDmaHeap,0},&b,sizeof b);
  Require(!b.ret&&b.bo_id&&b.gpu_va,"alloc");
  SubmitCmd(BoFreeReq{{6,24,0,0},b.bo_id,0});
 }
};
struct Resource {
 Device& dev;
 Id resource=0,alloc=0;
 explicit Resource(Device& d):dev(d){}
 ~Resource(){
  if(resource||alloc){
   D3DKMT_DESTROYALLOCATION2 x{};x.hDevice=dev.id;x.hResource=resource;
   if(!resource){x.phAllocationList=&alloc;x.AllocationCount=1;}
   const NTSTATUS st=D3DKMTDestroyAllocation2(&x);(void)st;
  }
 }
 void Create(u32 kind,bool image=false){
  VkbAllocPriv v{};v.magic=kAllocMagic;v.kind=kind;v.ctxId=dev.info.ctxId;
  v.boSize=65536;v.boFlags=kind==1?VKB_BO_CPU_VISIBLE|VKB_BO_CACHEABLE:VKB_BO_SCANOUT;
  if(image){v.width=123;v.height=128;v.stride=512;v.format=87;}
  D3DDDI_ALLOCATIONINFO2 i{};i.pPrivateDriverData=&v;i.PrivateDriverDataSize=sizeof v;
  D3DKMT_CREATEALLOCATION c{};c.hDevice=dev.id;c.NumAllocations=1;c.pAllocationInfo2=&i;
  c.Flags.CreateResource=1;
  if(kind==VKB_ALLOC_SHARED_DMAHEAP){
   c.Flags.CreateShared=1;c.Flags.NtSecuritySharing=1;
  }
  Check(D3DKMTCreateAllocation2(&c),kind==1?"create-arena":"create-shared");
  resource=c.hResource;alloc=i.hAllocation;
 }
 void CheckSurface(const VkbBoQueryPkt& bo){
  VkbSurfacePkt q{};q.hAllocation=alloc;
  dev.Escape(VKB_ESC_SURFACE_QUERY,q);
  Require(q.width==123&&q.height==128&&q.stride==512&&q.dxgiFormat==87&&!q.primary&&
          q.gpuVa==bo.gpuVa&&q.resId==bo.resId&&q.size==bo.size,"shared-surface");
  printf("{\"surface\":%u,\"ctx\":%u,\"gpuVa\":\"0x%" PRIx64 "\",\"stride\":%u}\n",
         q.resId,dev.info.ctxId,q.gpuVa,q.stride);
 }
 VkbBoQueryPkt Query(u32 kind){
  VkbBoQueryPkt q{};q.hAllocation=alloc;
  dev.Escape(VKB_ESC_BO_QUERY,q);
  printf("{\"kind\":%u,\"res\":%u,\"gpuVa\":\"0x%" PRIx64 "\",\"size\":%" PRIu64 ",\"offset\":%" PRIu64 "}\n",q.kind,q.resId,q.gpuVa,q.size,q.arenaOffset);
  Require(q.kind==kind&&q.gpuVa&&q.resId&&q.size==65536,"bo-query");return q;
 }
};
struct Paging {
 D3DKMT_CREATEPAGINGQUEUE q{};
 explicit Paging(Id d){q.hDevice=d;Check(D3DKMTCreatePagingQueue(&q),"paging-queue");}
 ~Paging(){D3DDDI_DESTROYPAGINGQUEUE x{};x.hPagingQueue=q.hPagingQueue;const NTSTATUS st=D3DKMTDestroyPagingQueue(&x);(void)st;}
};
static void Arena(Device& d){
 Paging paging(d.id);
 Resource r(d);r.Create(VKB_ALLOC_ARENA_BO);
 D3DDDI_MAKERESIDENT m{};m.hPagingQueue=paging.q.hPagingQueue;m.NumAllocations=1;m.AllocationList=&r.alloc;
 NTSTATUS s=D3DKMTMakeResident(&m);
 Check(s,"resident");
 if(s==0x103){
  D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMCPU w{};w.hDevice=d.id;w.ObjectCount=1;
  w.ObjectHandleArray=&paging.q.hSyncObject;w.FenceValueArray=&m.PagingFenceValue;
  Check(D3DKMTWaitForSynchronizationObjectFromCpu(&w),"residency-fence");
 }
 D3DKMT_LOCK2 lock{};lock.hDevice=d.id;lock.hAllocation=r.alloc;
 Check(D3DKMTLock2(&lock),"lock");
 bool valid=false;
 try{
  auto q=r.Query(VKB_ALLOC_ARENA_BO);
  Require(q.arenaOffset>=(4ull<<20)&&q.gpuVa==d.info.arenaGpuVa+q.arenaOffset,"arena-offset");
  auto p=(volatile u64*)lock.pData;
  if(p){p[0]=0x564b425f4152454eULL;MemoryBarrier();valid=p[0]==0x564b425f4152454eULL;}
 }catch(...){
  D3DKMT_UNLOCK2 x{};x.hDevice=d.id;x.hAllocation=r.alloc;const NTSTATUS st=D3DKMTUnlock2(&x);(void)st;throw;
 }
 D3DKMT_UNLOCK2 x{};x.hDevice=d.id;x.hAllocation=r.alloc;
 Check(D3DKMTUnlock2(&x),"unlock");
 D3DKMT_EVICT ev{};ev.hDevice=d.id;ev.NumAllocations=1;ev.AllocationList=&r.alloc;
 Check(D3DKMTEvict(&ev),"evict");Require(valid,"arena-readback");
}
struct SharedHandle {HANDLE nt=nullptr;~SharedHandle(){if(nt)CloseHandle(nt);}};
static void Share(Device&a,bool image=false){
 Resource r(a);r.Create(VKB_ALLOC_SHARED_DMAHEAP,image);
 SharedHandle h;
 OBJECT_ATTRIBUTES oa{};oa.Length=sizeof oa;
 Check(D3DKMTShareObjects(1,&r.resource,&oa,GENERIC_ALL,&h.nt),"share");
 if(!h.nt)throw Failure{"share",-1};
 auto qa=r.Query(2);
 if(image)r.CheckSurface(qa);
 wchar_t path[MAX_PATH]{},cmd[128]{};
 DWORD len=GetModuleFileNameW(nullptr,path,MAX_PATH);
 Require(len&&len<MAX_PATH,"child-path");
 swprintf_s(cmd,L"vkbdiag.exe --phase2-child %llu %u%ls",(unsigned long long)h.nt,qa.resId,image?L" surface":L"");
 Require(SetHandleInformation(h.nt,HANDLE_FLAG_INHERIT,HANDLE_FLAG_INHERIT)!=0,"inherit");
 STARTUPINFOEXW si{};si.StartupInfo.cb=sizeof si;
 SIZE_T bytes=0;InitializeProcThreadAttributeList(nullptr,1,0,&bytes);
 if(!bytes)throw Failure{"attributes",-1};
 std::vector<unsigned char> buf(bytes);
 si.lpAttributeList=(LPPROC_THREAD_ATTRIBUTE_LIST)buf.data();
 if(!si.lpAttributeList||!InitializeProcThreadAttributeList(si.lpAttributeList,1,0,&bytes))
  throw Failure{"attributes",-1};
 PROCESS_INFORMATION pi{};
 BOOL ok=UpdateProcThreadAttribute(si.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
  &h.nt,sizeof h.nt,nullptr,nullptr)&&CreateProcessW(path,cmd,nullptr,nullptr,TRUE,
  EXTENDED_STARTUPINFO_PRESENT,nullptr,nullptr,&si.StartupInfo,&pi);
 DeleteProcThreadAttributeList(si.lpAttributeList);
 SetHandleInformation(h.nt,HANDLE_FLAG_INHERIT,0);
 if(!ok||!pi.hThread||!pi.hProcess){
  if(pi.hThread)CloseHandle(pi.hThread);
  if(pi.hProcess)CloseHandle(pi.hProcess);
  throw Failure{"child-start",-1};
 }
 CloseHandle(pi.hThread);
 DWORD code=0;
 if(WaitForSingleObject(pi.hProcess,30000)==WAIT_OBJECT_0)GetExitCodeProcess(pi.hProcess,&code);
 else {TerminateProcess(pi.hProcess,0);WaitForSingleObject(pi.hProcess,5000);}
 CloseHandle(pi.hProcess);
 Require((code&0xffff0000u)==0x564b0000u,"child-open");
 code&=0xffff;Require(code>=2&&code!=a.info.ctxId,"child-context");
 Require(r.Query(2).gpuVa==qa.gpuVa,"parent-after-close");
 if(image)r.CheckSurface(qa);
 printf("{\"child_context\":%lu,\"shared_res\":%u}\n",code,qa.resId);
}
static int Child(Id adapter,const char* value,const char* expected,bool image){
 try{
 SharedHandle h;h.nt=(HANDLE)_strtoui64(value,nullptr,10);
 Device b(adapter);b.Init();
 D3DKMT_QUERYRESOURCEINFOFROMNTHANDLE q{};q.hDevice=b.id;q.hNtHandle=h.nt;
 Check(D3DKMTQueryResourceInfoFromNtHandle(&q),"query-nt");Require(q.NumAllocations==1,"nt-count");
 std::vector<unsigned char> priv(q.TotalPrivateDriverDataSize),res(q.ResourcePrivateDriverDataSize),rt(q.PrivateRuntimeDataSize);
 D3DDDI_OPENALLOCATIONINFO2 i{};
 D3DKMT_OPENRESOURCEFROMNTHANDLE o{};o.hDevice=b.id;o.hNtHandle=h.nt;
 o.NumAllocations=1;o.pOpenAllocationInfo2=&i;
 o.pTotalPrivateDriverDataBuffer=priv.data();o.TotalPrivateDriverDataBufferSize=q.TotalPrivateDriverDataSize;
 o.pResourcePrivateDriverData=res.data();o.ResourcePrivateDriverDataSize=q.ResourcePrivateDriverDataSize;
 o.pPrivateRuntimeData=rt.data();o.PrivateRuntimeDataSize=q.PrivateRuntimeDataSize;
 Resource other(b);
 Check(D3DKMTOpenResourceFromNtHandle(&o),"open-nt");
 other.resource=o.hResource;other.alloc=i.hAllocation;
 auto qb=other.Query(2);
 if(image)other.CheckSurface(qb);
 Require(qb.resId==strtoul(expected,nullptr,10),"shared-res-id");
 Require(b.info.ctxId<=0xffff,"child-id");return (int)(0x564b0000u|b.info.ctxId);
 }catch(const Failure&){return 0;}
}
static int Run(Id adapter,bool image){
 try{
  Device a(adapter),b(adapter);a.Init();b.Init();
  Require(a.info.ctxId!=b.info.ctxId,"distinct-contexts");
  a.Test();b.Test();Arena(a);Share(a);
  if(image)Share(a,true);
  printf("{\"phase2\":true,\"contexts\":[%u,%u]}\n",a.info.ctxId,b.info.ctxId);
  return 0;
 }catch(const Failure& f){printf("{\"phase2\":false,\"step\":\"%s\",\"status\":\"0x%08lx\"}\n",f.step,ULONG(f.code));return 6;}
}
}
