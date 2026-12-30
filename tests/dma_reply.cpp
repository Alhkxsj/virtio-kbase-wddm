#include "../kmd/dma_reply.h"
#include <cstdlib>
using namespace wire;

static void check(const BoAllocRsp& reply,bool expected,u32 expectedFree){
 u32 freed=0;
 bool accepted=AcceptDmaReply(reply,8192,[&](u32 id){
  if(freed||!id)std::abort();
  freed=id;
 });
 if(accepted!=expected||freed!=expectedFree)std::abort();
}
int main(){
 BoAllocRsp r{sizeof(BoAllocRsp),0,7,0,4096,8192};
 check(r,true,0);
 r.size=16384;
 check(r,true,0);
 r.size=8191;
 check(r,false,7);
 r.size=8192;
 r.gpu_va=0;
 check(r,false,7);
 r.gpu_va=4096;
 for(u32 len=0;len<=sizeof r+1;len++){
  r.len=len;
  check(r,len==sizeof r,len>=12&&len!=sizeof r?7u:0u);
 }
 r.len=sizeof r;
 r.ret=-1;
 check(r,false,0);
 r.ret=0;
 r.bo_id=0;
 check(r,false,0);
}
