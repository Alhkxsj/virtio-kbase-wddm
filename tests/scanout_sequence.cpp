#include <cstdlib>
#include <cstdint>
#include <string>
namespace simulation {
static void require(bool success){if(!success)std::abort();}
using u32=uint32_t;
using u64=uint64_t;
constexpr u32 kFmtB8G8R8X8=1,kFourccXrgb8888=2;
struct VkbAlloc {
 bool primary;
 u32 width,height,stride,format,fourcc,resId;
 u64 gpuVa;
};
struct Adapter {
 bool cursorVisible=false,cursorReady=false;
 bool online=true,fault=false,visible=true;
 VkbAlloc saved{};
 VkbAlloc* activePrimary=&saved;
 u32 dispW=1920,dispH=1080;
 char failure=0;
 std::string log;
 bool record(char event){
  log+=event;
  return event!=failure;
 }
};
static bool AllocateScanout(Adapter*a,VkbAlloc* al){
 require(al->primary && al->stride==al->width*4);
 require((al->width==1920 && al->height==1080)||(al->width==1024 && al->height==768));
 al->resId=3;
 al->gpuVa=4096;
 return a->record('A');
}
static bool EnsureScanout(Adapter*a,VkbAlloc*){return a->record('E');}
static bool ApplyScanout(Adapter*a,const VkbAlloc* al,bool visible){
 return a->record(!visible?'H':al==a->activePrimary?'R':'S');
}
static bool DestroyDmaHeapScanout(Adapter*a,VkbAlloc* al){
 require(al!=a->activePrimary);
 return a->record('D');
}
static bool SyncCursorVisibility(Adapter* a,bool show){return a->record(show?'C':'c');}
#include "../kmd/scanout_sequence.h"

static void check(char failure,const char* log,u32 expected,bool visible=true){
 Adapter a;
 a.failure=failure;
 a.visible=visible;
 u32 done=99,res=99;
 u64 va=99;
 const bool ok=TestScanoutSequence(&a,2,&done,&va,&res);
 require(ok==(failure==0) && a.log==log && done==expected);
 require(res==(failure=='A'?0u:3u) && va==(failure=='A'?0u:4096u));
 require(a.activePrimary==&a.saved && a.visible==visible);
}
void run(){
 check(0,"ASHDASHDR",2);
 check(0,"ASHDASHD",2,false);
 check('A',"AR",0);
 for(char failure:std::string("SHD"))check(failure,"ASHDR",0);
 check('R',"ASHDASHDR",2);
 Adapter a;
 a.failure='H';
 require(!ChangeVisibility(&a,false) && a.visible);
 a.failure='E';
 require(ChangeVisibility(&a,false) && !a.visible);
 require(!ChangeVisibility(&a,true) && !a.visible);
 a.failure='R';
 require(!ChangeVisibility(&a,true) && !a.visible);
 a.failure=0;
 require(ChangeVisibility(&a,true) && a.visible);
 require(a.log=="HHEERER");
 Adapter b;
 b.cursorVisible=b.cursorReady=true;
 b.failure='c';
 require(!ChangeVisibility(&b,false)&&b.visible&&b.log=="c");
 b.failure='H';b.log.clear();
 require(!ChangeVisibility(&b,false)&&b.visible&&b.log=="cHC");
 b.failure=0;b.log.clear();
 require(ChangeVisibility(&b,false)&&!b.visible&&b.log=="cH");
 b.failure='C';b.log.clear();
 require(!ChangeVisibility(&b,true)&&!b.visible&&b.log=="ERCH");
 b.failure=0;b.log.clear();
 require(ChangeVisibility(&b,true)&&b.visible&&b.log=="ERC");
 a.activePrimary=nullptr;
 require(ChangeVisibility(&a,false) && !a.visible && a.log=="HHEERER");
}
}
int main(){simulation::run();}
