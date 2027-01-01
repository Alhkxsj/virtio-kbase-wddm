// Run the real display loop with synthetic interrupt time and wait completions.
#include "../kmd/display_math.h"
#include <cassert>
using namespace wire;
using PVOID=void*;
using VOID=void;
using ULONGLONG=u64;
using LONGLONG=long long;
struct LARGE_INTEGER{LONGLONG QuadPart;};
constexpr int Executive=0,KernelMode=0,WaitAny=0,IO_NO_INCREMENT=0,STATUS_SUCCESS=0;
constexpr int EX_TIMER_HIGH_RESOLUTION=1;
constexpr bool TRUE=true,FALSE=false;
struct Adapter{
 int vsyncEnabled=1,workerStop=0,flipEvent=0,workerExited=0;
 u32 dispH=720;
};
static Adapter a;
static bool high,deleted,cancelled;
static int step,notifications;
static u64 now,due;
u64 KeQueryInterruptTimePrecise(u64* counter){*counter=now;return now;}
int ReadNoFence(int* p){return *p;}
u32 ReadUInt32NoFence(u32* p){return *p;}
int InterlockedCompareExchange(int* p,int,int){return *p;}
void* ExAllocateTimer(void*,void*,int flags){
 assert(flags==EX_TIMER_HIGH_RESOLUTION);
 return high?&due:nullptr;
}
void ExSetTimer(void* t,LONGLONG delay,int period,void*){
 assert(t==&due&&delay<0&&!period);
 due=now-delay;
}
void ExCancelTimer(void* t,void*){assert(t==&due);cancelled=true;}
void ExDeleteTimer(void* t,bool cancel,bool wait,void*){
 assert(t==&due&&cancel&&wait);deleted=true;
}
static void wake(){
 switch(++step){
 case 1: assert(due==160000);now=80000;break; // flip wakes early
 case 2: assert(due==160000);now=due;break;
 case 3: assert(due==326667);now=due;break;
 case 4: assert(due>now);a.vsyncEnabled=0;break;
 default: assert(false);
 }
}
void KeWaitForMultipleObjects(int n,PVOID* objects,int,int,int,bool,void*,void*){
 assert(high&&n==2&&objects[0]==&a.flipEvent&&objects[1]==&due);
 wake();
}
[[gnu::noinline]] void KeWaitForSingleObject(void* event,int,int,bool,LARGE_INTEGER* delay){
 assert(event==&a.flipEvent);
 if(!delay){assert(!a.vsyncEnabled);a.workerStop=1;return;}
 assert(!high);due=now-delay->QuadPart;wake();
}
void ApplyPendingFlip(Adapter*){if(step==3)now+=500000;} // missed blanks coalesce
void NotifyVsync(Adapter*){assert(step==2||step==3);++notifications;}
void KeSetEvent(int* p,int,bool){*p=1;}
void PsTerminateSystemThread(int){}
#include <worker.inc>
int main(){
 do{
  a=Adapter{};now=due=0;notifications=step=0;
  WorkerMain(&a);
  assert(a.workerExited&&step==4&&notifications==2);
  assert(cancelled==high&&deleted==high);
  high=!high;
 }while(high);
}
