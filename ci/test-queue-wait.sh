#!/usr/bin/env bash
set -euo pipefail
W=$1
cat >"$W/queue_wait.cpp" <<'C'
#include <cassert>
using u64=unsigned long long;
struct Queue{int active=1,done=0,notify=0;};
struct Adapter{Queue q[2];int online=1, fault=0,notify[1]{},controlRekicks=0,controlRecoveries=0;};
struct LARGE_INTEGER{long long QuadPart;};
constexpr int Executive=0,KernelMode=0,FALSE=0,STATUS_SUCCESS=0;
static u64 now,finish;
static int kicks;
u64 KeQueryInterruptTime(){return now;}
void Drain(Adapter*,Queue& q){if(now>=finish)q.done=1;}
int KeWaitForSingleObject(int*done,int,int,int,LARGE_INTEGER*d){
 if(!*done)now-=d->QuadPart;
 return !*done;
}
int ReadNoFence(int*p){return *p;}
void Write16(int*,int id){assert(!id);++kicks;}
void InterlockedIncrement(int*p){++*p;}
C
sed -n '/^static bool WaitForCompletion/,/^}/p' kmd/transport.cpp >>"$W/queue_wait.cpp"
cat >>"$W/queue_wait.cpp" <<'C'
int main(){
 for(int idx=0;idx<=1;idx++)for(int mode=0;mode<=3;mode++)for(int t:{1,1000,1001,15000,15001,15250,15251,30000}){
  Adapter a;
  Queue& q=a.q[idx];
  if(mode==1)a.fault=1;
  if(mode==2)q.active=2;
  if(mode==3)a.online=0;
  now=kicks=0;finish=t*10000ULL;
  bool eligible=!idx&&(mode==0||mode==2);
  int deadline=eligible?15250:15000;
  assert(WaitForCompletion(&a,q,150000000ULL)==(t<=deadline));
  assert(now<=u64(deadline)*10000ULL);
  assert(kicks==(eligible&&mode==0?int(t>1000)+int(t>15000):0)&&kicks==a.controlRekicks);
  assert(a.controlRecoveries==int(eligible&&t>15000&&t<=deadline));
 }
}
C
for c in g++ clang++;do
 "$c" -include initializer_list -std=c++17 -Wall -Wextra -Werror -fsanitize=undefined -fsanitize-undefined-trap-on-error "$W/queue_wait.cpp" -o "$W/queue_waittest"
 "$W/queue_waittest"
done
