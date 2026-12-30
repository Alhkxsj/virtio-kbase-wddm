#include "../kmd/display_math.h"
#include <climits>
#include <cstdlib>
#include <initializer_list>
using namespace wire;
static void check(bool value){if(!value)std::abort();}
int main(){
 check(CursorLayout(64,64,256,63,63));
 check(!CursorLayout(0,64,256,0,0)&&!CursorLayout(65,1,260,0,0));
 check(!CursorLayout(64,64,255,0,0)&&!CursorLayout(10,10,40,10,0));
 check(!CursorLayout(64,64,UINT_MAX,0,0));
 check(CursorCoord(INT_MIN,63)==0&&CursorCoord(-3,4)==1&&CursorCoord(INT_MAX,1)==2147483648u);
 check(VirtualLine(0,720)==0&&VirtualLine(160000,720)==720);
 check(VirtualLine(166666,720)==749&&VirtualLine(166667,720)==0);
 check(VirtualLine(UINT64_MAX,2160)<2190);
 for(u64 t=0;t<10000000;t+=127){
  for(auto height:{480u,720u,1080u,2160u}){
   const u64 wait=UntilBlank(t,height);
   check(wait&&wait<=166667);
   check(VirtualLine(t+wait,height)==height);
   check(VirtualLine(t+wait-1,height)<height);
  }
  check(VirtualLine(t,1080)<1110);
  check(VirtualLine(t,1080)==VirtualLine(t+10000000,1080));
 }
}
