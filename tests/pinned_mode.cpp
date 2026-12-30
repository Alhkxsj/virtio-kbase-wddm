#include <cassert>
using NTSTATUS=int;
#define NT_SUCCESS(s) ((s)>=0)
#include "../kmd/pinned_mode.h"

struct Modes {
 int query, drop;
 mutable int calls=0;
 int pfnAcquirePinnedModeInfo(int, const int** mode) const {
  // Poison the output on failure to detect an invalid release.
  *mode=query==1?nullptr:&query;
  return query;
 }
 int pfnReleaseModeInfo(int,const int* mode) const {
  assert(mode==&query && query==0);
  ++calls;
  return drop;
 }
};

static void check(int get,int query,int drop,int release,int expected,bool expectedPin,int validation=0){
 Modes modes{query,drop};
 int sets=0;
 bool pinned=false;
 auto acquire=[&](int,int,int* set,const Modes** out){
  *set=42;
  *out=&modes;
  return get;
 };
 auto cleanup=[&](int,int set){
  assert(set==42);
  ++sets;
  return release;
 };
 auto status=QueryPinnedMode<int,Modes,int>(0,acquire,cleanup,pinned,[validation](int){return validation;});
 assert(status==expected && pinned==expectedPin);
 assert(sets==(get>=0?1:0));
 assert(modes.calls==(expectedPin?1:0));
}
int main(){
 check(0,0,0,0,0,true);
 check(0,1,0,0,0,false);
 check(-1,0,0,0,-1,false);
 check(0,-2,0,-4,-2,false);
 check(0,0,-3,-4,-3,true);
 check(0,1,0,-4,-4,false);
 check(0,0,0,0,-5,true,-5);
 check(0,0,-3,0,-3,true,-5);
 check(0,1,0,0,0,false,-5);
}
