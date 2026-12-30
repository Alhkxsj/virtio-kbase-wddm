#pragma once
#include "../include/kbase_wire.h"
namespace wire {
inline bool ArenaRange(u32 segment,u64 offset,u64 bytes,u64 capacity,u32 page){
 return segment==2&&page&&bytes&&offset%page==0&&offset<=capacity&&bytes<=capacity-offset;
}
template<class Allocation,class Device>
bool QueryReady(const Allocation& al,const Device* device){
 return al.resId&&al.gpuVa&&(al.ownerDev!=device||al.ownerCtx==device->ctxId);
}
}
