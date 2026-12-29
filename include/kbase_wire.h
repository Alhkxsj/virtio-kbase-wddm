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
constexpr u32 kShmemBytes=65536u;
constexpr u64 kBlobIdDmaHeap=1ULL<<62;
constexpr u32 kBoFlagScanoutDmaHeap=1u<<3;
constexpr u32 kFmtB8G8R8A8=1u;
constexpr u32 kFmtB8G8R8X8=2u;
constexpr u32 kFourccArgb8888=0x34325241u;
constexpr u32 kFourccXrgb8888=0x34325258u;
struct Header { u32 type,flags; u64 fence; u32 ctx; uint8_t ring,pad[3]; };
struct Rect { u32 x,y,w,h; };
struct DisplayOne { Rect r; u32 enabled,flags; };
struct DisplayInfo { Header h; DisplayOne pmodes[16]; };
struct Cap { u32 proto_version,caps; uint16_t major,minor; u32 gpu_id; u64 arena_size,vram_size; u32 max_gpuprops_size,group; };
struct Drm { u32 version,major,minor,patch,context,pad; Cap kbase; };
struct Cmd { u32 cmd,len,seqno,rsp_off; };
struct Props { Cmd hdr; u32 max_blob_size,guest_caps; };
struct Reply { u32 len; int32_t ret; u32 caps; uint16_t major,minor; u64 va,arena_size,vram; u32 csf[6],group,blob_size; };
struct Shared { u32 seq,offset,flush,status; u64 queue_seqno[64]; u32 head,tail,awake,pad; uint8_t fast_ring[8192]; u64 request,reply,words[2]; u32 valid,reserved; };
struct Pair { Header h; u32 a,b; };
struct Context { Header h; u32 len,init; char name[64]; };
struct Blob { Header h; u32 id,mem,flags,count; u64 blob_id,size; };
struct Map { Header h; u32 id,pad; u64 offset; };
struct SetScanoutBlob { Header h; Rect r; u32 scanout,res,width,height,format,pad; u32 strides[4],offsets[4]; };
struct ResourceFlush { Header h; Rect r; u32 resource_id,pad; };
struct CursorPos { u32 scanout,x,y,pad; };
struct UpdateCursor { Header h; CursorPos pos; u32 res,hot_x,hot_y,pad; };
struct BoAllocReq { Cmd hdr; u64 size; u32 flags,mem_group; };
struct BoAllocRsp { u32 len; int32_t ret; u32 bo_id,pad; u64 gpu_va,size; };
struct BoFreeReq { Cmd hdr; u32 bo_id,pad; };
struct ScanoutBindReq { Cmd hdr; u32 bo_id,res_id,width,height,stride,fourcc; u64 modifier; };
struct ScanoutBindRsp { u32 len; int32_t ret; };
struct ResGetGpuVaReq { Cmd hdr; u32 res_id,pad; };
struct ResGetGpuVaRsp { u32 len; int32_t ret; u64 arena_offset,gpu_va,size; };
struct Submit { Pair prefix; Props request; };
struct SubmitBoAlloc { Pair prefix; BoAllocReq request; };
struct SubmitBoFree { Pair prefix; BoFreeReq request; };
struct SubmitScanoutBind { Pair prefix; ScanoutBindReq request; };
struct SubmitResGpuVa { Pair prefix; ResGetGpuVaReq request; };
static_assert(sizeof(Header)==24 && offsetof(Header,ctx)==16);
static_assert(sizeof(DisplayInfo)==408 && offsetof(DisplayInfo,pmodes)==24);
static_assert(sizeof(Cap)==40 && sizeof(Drm)==64 && offsetof(Drm,kbase)==24);
static_assert(sizeof(Shared)==8776 && offsetof(Shared,fast_ring)==544);
static_assert(sizeof(Reply)==72 && sizeof(Props)==24 && sizeof(Cmd)==16);
static_assert(sizeof(Pair)==32 && sizeof(Context)==96 && sizeof(Blob)==56 && sizeof(Map)==40 && sizeof(Submit)==56);
static_assert(sizeof(SetScanoutBlob)==96 && offsetof(SetScanoutBlob,width)==48 && offsetof(SetScanoutBlob,strides)==64 && offsetof(SetScanoutBlob,offsets)==80);
static_assert(sizeof(ResourceFlush)==48 && offsetof(ResourceFlush,resource_id)==40);
static_assert(sizeof(UpdateCursor)==56 && offsetof(UpdateCursor,res)==40 && offsetof(UpdateCursor,hot_x)==44);
static_assert(sizeof(BoAllocReq)==32 && sizeof(BoAllocRsp)==32 && sizeof(BoFreeReq)==24);
static_assert(sizeof(ScanoutBindReq)==48 && sizeof(ScanoutBindRsp)==8);
static_assert(sizeof(ResGetGpuVaReq)==24 && sizeof(ResGetGpuVaRsp)==32);
}

namespace wire {
constexpr u32 kMaxRequest=3840, kMaxResponse=4096;
struct SubmitBuffer { Pair prefix; uint8_t data[kMaxRequest]; };
static_assert(sizeof(SubmitBuffer)==3872 && offsetof(SubmitBuffer,data)==32);
static_assert(sizeof(SubmitBuffer)<=4096);
}
