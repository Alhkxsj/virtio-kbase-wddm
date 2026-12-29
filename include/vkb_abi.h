#pragma once
#ifdef __cplusplus
#include "kbase_wire.h"
#define VKB_ASSERT static_assert
#else
#include <stdint.h>
#include <stddef.h>
#define VKB_ASSERT _Static_assert
#endif
enum {
 VKB_ESC_QUERY_INFO=1,
 VKB_ESC_RUN_NOP_BENCH=2,
 VKB_ESC_PROBE_ARENA=3,
 VKB_ESC_SCANOUT_TEST=4,
 VKB_ESC_CURSOR_TEST=5
};
typedef struct VkbHeader { uint32_t size; uint16_t major,minor; uint32_t op,flags; uint64_t epoch,cookie; } VkbHeader;
typedef struct Packet {
 VkbHeader h;
 uint64_t bar[3];
 uint32_t count,completed,gpu,caps,queues[2],capset,props;
 uint16_t subVendor,subSystem;
 uint32_t width,height,scanoutResId,activePrimaryResId,diagFlags;
 uint64_t scanoutVa;
} Packet;
VKB_ASSERT(sizeof(VkbHeader)==32 && offsetof(VkbHeader,epoch)==16,"incompatible ABI layout");
VKB_ASSERT(sizeof(Packet)==120 && offsetof(Packet,subVendor)==88 && offsetof(Packet,scanoutVa)==112,"incompatible ABI layout");
#ifdef __cplusplus
inline bool Golden(){
 wire::Header h{0x207,1,0x1122334455667788ULL,7,2,{}};
 const unsigned char bytes[]={7,2,0,0,1,0,0,0,0x88,0x77,0x66,0x55,0x44,0x33,0x22,0x11,7,0,0,0,2,0,0,0};
 for(unsigned i=0;i<sizeof h;i++) if(reinterpret_cast<unsigned char*>(&h)[i]!=bytes[i])return false;
 return true;
}

#endif

// Phase 2. Offsets are relative to the response area after wire::Shared.
// Request data includes one wire::Cmd. The kernel stamps seqno and rsp_off.
enum {
 VKB_ESC_CTX_INIT=10,VKB_ESC_CCMD_SUBMIT=11,VKB_ESC_SHMEM_POLL=12,VKB_ESC_BO_QUERY=13,VKB_ESC_SURFACE_QUERY=14,
 VKB_SUBMIT_SYNC_RSP=1,VKB_POLL_SNAPSHOT=0xffffffffu,
 VKB_ALLOC_STANDARD=0,VKB_ALLOC_ARENA_BO=1,VKB_ALLOC_SHARED_DMAHEAP=2,
 VKB_BO_CPU_VISIBLE=1,VKB_BO_CACHEABLE=2,VKB_BO_SCANOUT=4
};
enum { kAllocMagic=0x31424B56u, VKB_REQ_MAX=3840, VKB_RSP_MAX=4096 };
typedef struct VkbAllocPriv {
 uint32_t magic,primary,width,height,stride,format,fourcc,vidPnSourceId;
 uint32_t kind,ctxId;
 uint64_t boSize;
 uint32_t boFlags,reserved;
} VkbAllocPriv;
typedef struct VkbCtxInitPkt {
 VkbHeader h;
 uint32_t ctxId,gpuId,caps;
 uint16_t uapiMajor,uapiMinor;
 uint64_t arenaGpuVa,arenaSize,vramSize;
 uint32_t csf[6],group,propsSize;
 uint8_t propsBlob[4096];
} VkbCtxInitPkt;
typedef struct VkbCcmdSubmitPkt {
 VkbHeader h;
 uint32_t reqLen,rspOff,rspLen,flags;
 uint8_t reqData[VKB_REQ_MAX];
 uint32_t status,shmemSeq;
 uint64_t queueSeqno[64];
 uint8_t rspData[VKB_RSP_MAX];
} VkbCcmdSubmitPkt;
typedef struct VkbShmemPollPkt {
 VkbHeader h;
 uint32_t waitSlot,timeoutMs;
 uint64_t waitTarget;
 uint32_t status,shmemSeq;
 uint64_t queueSeqno[64];
} VkbShmemPollPkt;
typedef struct VkbBoQueryPkt {
 VkbHeader h;
 uint32_t hAllocation,resId,hostBoId,kind;
 uint64_t gpuVa,size,arenaOffset;
} VkbBoQueryPkt;
typedef struct VkbSurfacePkt {
 VkbHeader h;
 uint32_t hAllocation,resId,width,height,stride,dxgiFormat,primary,reserved;
 uint64_t gpuVa,size;
} VkbSurfacePkt;
VKB_ASSERT(sizeof(VkbSurfacePkt)==80 && offsetof(VkbSurfacePkt,gpuVa)==64,"incompatible surface ABI");
VKB_ASSERT(sizeof(VkbAllocPriv)==56 && offsetof(VkbAllocPriv,kind)==32 && offsetof(VkbAllocPriv,boSize)==40,"incompatible ABI layout");
VKB_ASSERT(sizeof(VkbCtxInitPkt)==4200 && offsetof(VkbCtxInitPkt,arenaGpuVa)==48 && offsetof(VkbCtxInitPkt,propsBlob)==104,"incompatible ABI layout");
VKB_ASSERT(sizeof(VkbCcmdSubmitPkt)==8504 && offsetof(VkbCcmdSubmitPkt,reqData)==48 && offsetof(VkbCcmdSubmitPkt,queueSeqno)==3896 && offsetof(VkbCcmdSubmitPkt,rspData)==4408,"incompatible ABI layout");
VKB_ASSERT(sizeof(VkbShmemPollPkt)==568 && offsetof(VkbShmemPollPkt,waitTarget)==40 && offsetof(VkbShmemPollPkt,queueSeqno)==56,"incompatible ABI layout");
VKB_ASSERT(sizeof(VkbBoQueryPkt)==72 && offsetof(VkbBoQueryPkt,hAllocation)==32 && offsetof(VkbBoQueryPkt,gpuVa)==48,"incompatible ABI layout");
#undef VKB_ASSERT
