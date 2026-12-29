#pragma once
#ifndef _KERNEL_MODE
#include <stdint.h>
#else
using uint8_t=UCHAR; using uint16_t=USHORT; using uint32_t=unsigned int; using uint64_t=unsigned __int64; using int32_t=int;
#endif
#include <stddef.h>
namespace wire {
using u32=uint32_t;
using u64=uint64_t;
struct Header { u32 type,flags; u64 fence; u32 ctx; uint8_t ring,pad[3]; };
struct Cap { u32 proto_version,caps; uint16_t major,minor; u32 gpu_id; u64 arena_size,vram_size; u32 max_gpuprops_size,group; };
struct Drm {u32 version,major,minor,patch,context,pad; Cap kbase;};
struct Cmd {u32 cmd,len,seqno,rsp_off;};
struct Props { Cmd hdr; u32 max_blob_size,guest_caps; };
struct Reply {u32 len; int32_t ret; u32 caps; uint16_t major,minor; u64 va,arena_size,vram; u32 csf[6],group,blob_size;};
struct Shared {u32 seq,offset,flush,status; u64 queue_seqno[64]; u32 head,tail,awake,pad; uint8_t fast_ring[8192]; u64 request,reply,words[2]; u32 valid,reserved;};
struct Pair {Header h; u32 a,b;};
struct Context {Header h; u32 len,init; char name[64];};
struct Blob {Header h; u32 id,mem,flags,count; u64 blob_id,size;};
struct Map {Header h;u32 id,pad;u64 offset;};
struct Submit {Pair prefix; Props request;};
static_assert(sizeof(Header)==24 && offsetof(Header,ctx)==16);
static_assert(sizeof(Cap)==40 && sizeof(Drm)==64 && offsetof(Drm,kbase)==24);
static_assert(sizeof(Shared)==8776 && offsetof(Shared,fast_ring)==544);
static_assert(sizeof(Reply)==72 && sizeof(Props)==24 && sizeof(Cmd)==16);
static_assert(sizeof(Pair)==32 && sizeof(Context)==96 && sizeof(Blob)==56 && sizeof(Map)==40 && sizeof(Submit)==56);
}
