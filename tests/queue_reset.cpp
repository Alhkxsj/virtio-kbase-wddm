// Host test of the real MMIO reset and shutdown paths.
#include <initializer_list>
#include <cassert>
#include <cstring>
using u64 = unsigned long long;
using KIRQL = int;
struct LARGE_INTEGER { long long QuadPart; };
struct Queue { unsigned char *data; int active; };
struct Region { void *va; };
struct State { void clear() {} };
struct Dx {
 void *DeviceHandle;
 void DxgkCbUnmapMemory(void*,void*) {}
};
struct Adapter {
 unsigned char *common;
 bool resetPending,context,blob,cursorVisible,cursorReady;
 int fault,online,fenceLock,fenceDpc,lastSubmittedFence,lastCompletedFence,cursorId,flipPending;
 State fences,flips;
 Queue q[2];
 Region bars[3];
 Dx dx;
};
static int writes,freed,delays;
static u64 now,ack;
static bool drained;
static void WRITE_REGISTER_UCHAR(unsigned char*,int value){assert(!value);++writes;}
static unsigned char READ_REGISTER_UCHAR(unsigned char*){return now<ack?15:0;}
static void KeStallExecutionProcessor(int us){now+=us*10;}
static u64 KeQueryInterruptTime(){return now;}
constexpr int KernelMode=0,FALSE=0;
static void KeDelayExecutionThread(int,int,LARGE_INTEGER* d){
 assert(d->QuadPart<0);
 now-=d->QuadPart;
 ++delays;
}
static void MmFreeContiguousMemory(void* p){assert(p&&drained&&now>=ack);++freed;}
static void KeFlushQueuedDpcs(){drained=true;}
static void KeRemoveQueueDpc(int*){}
static void KeAcquireSpinLock(int*,int* p){*p=0;}
static void KeReleaseSpinLock(int*,int){}
static void InterlockedExchange(int* p,int n){*p=n;}
static int ReadNoFence(int* p){return *p;}
static void Close(Adapter*){}
static void SetActivePrimary(Adapter*,void*){}
#define RtlZeroMemory(p,n) std::memset(p,0,n)
#include "reset_body.inc"

int main(){
 unsigned char bar[64]{},ring[2]{};
 for(int count:{0,1,2})for(u64 latency:{0ULL,100ULL,200000ULL,2000000ULL}){
  Adapter a{};
  a.common=bar;
  a.online=1;
  for(int i=0;i<count;++i)a.q[i]={ring+i,1};
  now=0;ack=latency;drained=false;delays=freed=writes=0;
  const bool timeout=latency>1000000;
  assert(Shutdown(&a)==!timeout);
  assert(drained&&!a.online&&!a.common&&writes==1);
  assert(a.resetPending==timeout&&a.fault==int(timeout));
  assert(now<=1010000 && (delays>0)==(latency>500));
  assert(freed==(timeout?0:count));
  // Stopping a second time without MMIO cannot count as an acknowledgement.
  assert(Shutdown(&a)==!timeout && writes==1);
  if(timeout){
   assert(freed==0);
   for(int i=0;i<count;++i)assert(a.q[i].data==ring+i);
   a.common=bar;ack=now+20000;
   assert(Reset(&a)&&!a.resetPending);
   ReleaseQueues(&a);
  }
  assert(freed==count);
  for(auto& q:a.q)assert(!q.data&&!q.active);
  assert(Shutdown(&a)&&freed==count);
 }
}
