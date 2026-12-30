#include "../kmd/residency.h"
#include <cstdlib>
using namespace wire;
static void check(bool v){if(!v)std::abort();}
struct Device {u32 ctxId;};
struct Allocation {u32 resId;u64 gpuVa;Device* ownerDev;u32 ownerCtx;};
int main(){
 check(ArenaRange(2,4096,4096,8192,4096));
 check(!ArenaRange(2,4096,4097,8192,4096));
 check(!ArenaRange(2,4097,1,8192,4096));
 check(!ArenaRange(1,0,4096,8192,4096));
 check(!ArenaRange(2,UINT64_MAX-4095,4096,UINT64_MAX,4096));
 check(!ArenaRange(2,0,0,8192,4096));
 Device owner{1},other{2};
 Allocation al{1,4096,&owner,1};
 check(QueryReady(al,&owner)&&QueryReady(al,&other));
 owner.ctxId=3;
 check(!QueryReady(al,&owner));
 al.resId=0;
 check(!QueryReady(al,&other));
 al.resId=2;al.gpuVa=0;
 check(!QueryReady(al,&other));
}
