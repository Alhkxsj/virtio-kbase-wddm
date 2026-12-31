#!/usr/bin/env bash
set -euo pipefail
W=$1
cat >"$W/queue_wait.cpp" <<'C'
#include <cassert>
#include "include/kbase_wire.h"
using wire::Header;
using u64=unsigned long long;
using USHORT=unsigned short;
using ULONG=unsigned int;
struct Queue{
 int active=1,done=0,notify=0;
 USHORT n=256,used=0;
 ULONG length=0;
 unsigned char *data=nullptr;
};
struct Adapter{Queue q[2];int online=1, fault=0,notify[1]{},controlRekicks=0,controlRecoveries=0;};
struct LARGE_INTEGER{long long QuadPart;};
constexpr int Executive=0,KernelMode=0,FALSE=0,STATUS_SUCCESS=0;
static u64 now,finish;
static int kicks;
u64 KeQueryInterruptTime(){return now;}
static Adapter *adapter;
static Queue *pending;
static int malformed;
int InterlockedCompareExchange(int*p,int next,int old){
 int value=*p;
 if(value==old)*p=next;
 return value;
}
void InterlockedExchange(int*p,int next){*p=next;}
void KeMemoryBarrier(){}
void KeSetEvent(int*p,int,int){*p=1;}
void Drain(Adapter*,Queue&);
void publish(){
 auto &q=*pending;
 auto used=q.data+8192;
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
 if(pending&&now>=finish)publish();
 return !*done;
}
int ReadNoFence(int*p){return *p;}
void Write16(int*,int id){assert(!id);++kicks;}
void InterlockedIncrement(int*p){++*p;}
C
sed -n '/^void Drain(/,/^}/p; /^static bool WaitForCompletion/,/^}/p' kmd/transport.cpp >>"$W/queue_wait.cpp"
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
  assert(WaitForCompletion(&a,q,150000000ULL)==(t<=deadline));
  if(t<=deadline)assert(q.used==1&&q.length==(idx?0u:24u)&&!q.active&&q.done);
  else assert(q.used==0&&!q.done);
  assert(now<=u64(deadline)*10000ULL);
  assert(kicks==(eligible&&mode==0?int(t>1000)+int(t>15000):0)&&kicks==a.controlRekicks);
  assert(a.controlRecoveries==int(eligible&&t>15000&&t<=deadline));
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
  assert(a.fault==int(malformed!=0)&&a.controlRecoveries==int(!malformed));
  assert(kicks==2);
 }
}
C
for c in g++ clang++;do
 "$c" -I. -include initializer_list -std=c++17 -Wall -Wextra -Werror -fsanitize=undefined -fsanitize-undefined-trap-on-error "$W/queue_wait.cpp" -o "$W/queue_waittest"
 "$W/queue_waittest"
 echo "$c 70 queue wait and drain cases OK"
done
