#pragma once
#include "../include/kbase_wire.h"

namespace wire {
// Only a successful reply containing the full ID transfers ownership.
template<class Release>
bool AcceptDmaReply(const BoAllocRsp& rsp,u64 requested,Release release){
 if(rsp.len<offsetof(BoAllocRsp,pad)||rsp.ret||!rsp.bo_id)return false;
 if(rsp.len!=sizeof rsp||!rsp.gpu_va||rsp.size<requested){
  release(rsp.bo_id);
  return false;
 }
 return true;
}
}
