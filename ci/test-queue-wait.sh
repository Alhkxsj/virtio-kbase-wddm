#!/usr/bin/env bash
set -euo pipefail
W=$1
cat >"$W/queue_wait.cpp" <<'C'
#include <cassert>
#include <cstring>
#include "include/kbase_wire.h"
using wire::Header;
using wire::Cmd;
using wire::Pair;
using wire::u32;
using UCHAR=unsigned char;
using u64=unsigned long long;
using USHORT=unsigned short;
using ULONG=unsigned int;
struct Queue{
 int active=1,done=0,notify=0;
 USHORT n=256,used=0,avail=0;
 ULONG length=0;
 unsigned char *data=nullptr;
};
struct Adapter{u64 issued=0,prefix=0;Queue q[2];int online=1, fault=0,notify[1]{},controlRekicks=0,controlRecoveries=0;};
struct LARGE_INTEGER{long long QuadPart;};
constexpr int Executive=0,KernelMode=0,FALSE=0,STATUS_SUCCESS=0;
static u64 now,finish,resetAt;
static int diagnostics;
static int kicks;
static bool drainAtDeadline;
u64 KeQueryInterruptTime(){return now;}
static Adapter *adapter;
static Queue *pending;
static int malformed;
int InterlockedCompareExchange(int*p,int next,int old){
 int value=*p;
 if(value==old)*p=next;
 return value;
}
int InterlockedExchange(int*p,int next){int old=*p;*p=next;return old;}
void KeMemoryBarrier(){}
void KeSetEvent(int*p,int,int){*p=1;}
void Drain(Adapter*,Queue&);
void publish(){
 auto &q=*pending;
 auto used=q.data+8192;
 if(adapter->issued){
  Header response{};
  response.type=malformed==7?0x1200:0x1100;
  response.flags=malformed==9?0:1;
  response.ctx=reinterpret_cast<Header*>(q.data+12288)->ctx+(malformed==10);
  response.fence=adapter->issued-(malformed==6);
  std::memcpy(q.data+16384,&response,sizeof(response));
 }
 auto e=reinterpret_cast<ULONG*>(used+4+8*(q.used%q.n));
 e[0]=malformed==1?1:0;
 e[1]=&q==&adapter->q[1]?0:malformed==2?4097:malformed==4?23:malformed==5?0:24;
 *reinterpret_cast<USHORT*>(used+2)=USHORT(q.used+(malformed==3?2:1));
 // Model an already-running DPC or a lost interrupt requiring a polling drain.
 if(q.active==2){q.active=1;Drain(adapter,q);}
 pending=nullptr;
}
int KeWaitForSingleObject(int*done,int,int,int,LARGE_INTEGER*d){
 if(!*done)now-=d->QuadPart;
 if(drainAtDeadline){
  // DPC owns the ring at expiry, then returns it without finding a used entry.
  if(now==150000000ULL)pending->active=2;
  if(now==150010000ULL)pending->active=1;
 }
 if(resetAt&&now>=resetAt)adapter->fault=1;
 if(pending&&now>=finish)publish();
 return !*done;
}
int ReadNoFence(int*p){return *p;}
void Write16(int*,int id){assert(id==int(pending==&adapter->q[1]));++kicks;
 if(drainAtDeadline&&kicks==3)finish=now+50000;
}
void InterlockedIncrement(int*p){++*p;}
void KeClearEvent(int*p){*p=0;}
u64 Phys(unsigned char*){return 0;}
constexpr int PASSIVE_LEVEL=0, RTL_REGISTRY_SERVICES=0, REG_DWORD=0;
int KeGetCurrentIrql(){return PASSIVE_LEVEL;}
void TraceReg(const wchar_t*,ULONG){}
void RtlWriteRegistryValue(int,const wchar_t*,const wchar_t*,int,ULONG*,size_t){++diagnostics;}
#define RtlCopyMemory std::memcpy
#define RtlZeroMemory(p,n) std::memset(p,0,n)
C
sed -n '/^struct Desc /p' kmd/transport.cpp >>"$W/queue_wait.cpp"
sed -n '/^bool VkbRetirePrefix/,/^}/p' kmd/fence.cpp >>"$W/queue_wait.cpp"
sed -n '/^void Drain(/,/^}/p; /^static bool WaitForCompletion/,/^}/p; /^bool Transfer(/,/^}/p; /^bool TransferCursor(/,/^}/p' kmd/transport.cpp >>"$W/queue_wait.cpp"
cat >>"$W/queue_wait.cpp" <<'C'
int main(){
 for(int idx=0;idx<=1;idx++)for(int mode=0;mode<=3;mode++)for(int t:{1,1000,1001,15000,15001,15250,15251,30000}){
  alignas(ULONG) unsigned char ring[12288]{};
  Adapter a;
  Queue& q=a.q[idx];
  adapter=&a;pending=&q;q.data=ring;
  if(mode==1)a.fault=1;
  if(mode==2)q.active=2;
  if(mode==3)a.online=0;
  now=kicks=0;finish=t*10000ULL;
  bool eligible=!idx&&(mode==0||mode==2);
  int deadline=eligible?15250:15000;
  bool late=false;
  if(mode==1){
   assert(!WaitForCompletion(&a,q,150000000ULL,&late));
   assert(now==0&&!late&&!kicks);
   continue;
  }
  assert(WaitForCompletion(&a,q,150000000ULL,&late)==(t<=deadline));
  if(t<=deadline)assert(q.used==1&&q.length==(idx?0u:24u)&&!q.active&&q.done);
  else assert(q.used==0&&!q.done);
  assert(now<=u64(deadline)*10000ULL);
  assert(kicks==(eligible&&mode==0?int(t>1000)+int(t>15000):0)&&kicks==a.controlRekicks);
  assert(late==(eligible&&t>15000&&t<=deadline));
 }
 // Recover across both slot and USHORT wrap. Bad completions must fault,
 // never count as successful recovery.
 for(malformed=0;malformed<=5;malformed++){
  alignas(ULONG) unsigned char ring[12288]{};
  Adapter a;
  Queue& q=a.q[0];
  q.data=ring;q.used=65535;
  *reinterpret_cast<USHORT*>(ring+8194)=q.used;
  adapter=&a;pending=&q;
  now=kicks=0;finish=150010000ULL;
  assert(WaitForCompletion(&a,q,150000000ULL));
  assert(q.used==(malformed==3?1:0)&&!q.active&&q.done);
  assert(a.fault==int(malformed!=0)&&a.controlRecoveries==0);
  assert(kicks==2);
 }
 // Run the complete transfer path, including prefix retirement and a
 // second request, on both sides of the timeout and grace deadlines.
 for(int kind:{0,4,6,7,8,9,10})for(int t:{1,15001,15251}){
  malformed=kind;
  alignas(Header) unsigned char ring[20480]{};
  Adapter a;
  Queue& q=a.q[0];q.data=ring;
  adapter=&a;pending=&q;
  if(malformed==8)a.issued=1; // gap in timeline
  now=kicks=0;finish=t*10000ULL;
  Header h{};h.ctx=42;diagnostics=0;
  const bool valid=t<=15250&&(malformed==0||malformed==7);
  const bool success=valid&&malformed==0;
  assert(Transfer(&a,&h,sizeof(h),0x1100)==success);
  assert(diagnostics==(t>15250?6:0));
  assert(a.controlRecoveries==int(success&&t>15000));
  assert(a.fault==int(!valid)&&a.prefix==u64(valid));
  assert(q.avail==1&&kicks==(t==1?1:3));
  if(!valid){
   assert(!Transfer(&a,&h,sizeof(h),0x1100));
   assert(q.avail==1);
  }else{
   malformed=0;pending=&q;finish=now+10000;
   assert(Transfer(&a,&h,sizeof(h),0x1100));
   assert(a.prefix==2&&q.avail==2);
  }
 }
 // Miss both earlier notifications. Only a final kick after the DPC
 // releases the descriptor can complete the original submission.
 {
  alignas(Header) unsigned char ring[20480]{};
  Adapter a;
  Queue& q=a.q[0];q.data=ring;
  adapter=&a;pending=&q;
  malformed=0;now=kicks=diagnostics=0;
  finish=300000000ULL;drainAtDeadline=true;
  Header h{};
  assert(Transfer(&a,&h,sizeof h,0x1100));
  assert(!a.fault&&q.avail==1&&q.used==1&&a.prefix==1);
  assert(kicks==3&&a.controlRecoveries==1&&!diagnostics);
  assert(now==150060000ULL);
  drainAtDeadline=false;
 }
 // TDR marks the adapter faulted before joining the display worker.
 // A blocked transfer must stop polling without recycling the descriptor,
 // re-notifying the host or logging a spurious transport timeout.
 for(int idx:{0,1})for(int t:{1,1000,1001,4999,15000,15001}){
  if(idx&&t>=5000)continue;
  alignas(Header) unsigned char ring[20480]{};
  Adapter a;
  Queue& q=a.q[idx];q.data=ring;
  adapter=&a;pending=&q;
  malformed=0;now=kicks=diagnostics=0;
  finish=300000000ULL;resetAt=t*10000ULL;
  Header h{};
  auto submit=[&](){return idx?TransferCursor(&a,&h,sizeof h):Transfer(&a,&h,sizeof h,0x1100);};
  assert(!submit()&&a.fault&&now==resetAt);
  assert(!submit()&&q.avail==1&&q.active==1&&!q.used);
  assert(!diagnostics&&!a.prefix&&!a.controlRecoveries);
  assert(kicks==1+(!idx&&t>1000)+(!idx&&t>15000));
  // A racing DPC can still drain the old ring before reset. It cannot
  // revive the adapter, advance the prefix or unblock new submissions.
  publish();
  Drain(&a,q);
  assert(q.done&&q.used==1&&!q.active);
  assert(!submit()&&q.avail==1&&a.fault&&!a.prefix&&!a.controlRecoveries);
 }
}
C
for c in g++ clang++;do
 "$c" -I. -include initializer_list -std=c++17 -Wall -Wextra -Werror -fsanitize=undefined -fsanitize-undefined-trap-on-error "$W/queue_wait.cpp" -o "$W/queue_waittest"
 "$W/queue_waittest"
 echo "$c 102 queue wait, drain and transfer cases OK"
done
