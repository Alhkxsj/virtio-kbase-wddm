#pragma once
#include "../include/kbase_wire.h"
namespace csf {
using namespace wire;
struct Group {Cmd hdr;u64 tiler,fragment,compute,dvs;uint8_t streams,priority,tmax,fmax,cmax,handlers,pad[2];};
struct Result {u32 len;int32_t ret;u32 id,uid;};
struct Queue {Cmd hdr;u32 group,index,bytes;uint8_t priority,pad[3];};
struct Bound {Result result;u64 ring,event;};
struct Wait {Cmd hdr;u32 queue,flags;u64 target,ns;};
struct Progress {u32 len;int32_t ret;u64 current,extract;};
static_assert(sizeof(Group)==56&&sizeof(Queue)==32&&sizeof(Bound)==32&&sizeof(Wait)==40);
struct SubmitOne {Cmd hdr;u32 flags,count,queue,offset,bytes,pad;u64 target;};
static_assert(sizeof(SubmitOne)==48&&offsetof(SubmitOne,target)==40);
}
