#pragma once
#include "kbase_wire.h"
enum : uint32_t {
 VKB_ESC_QUERY_INFO=1,
 VKB_ESC_RUN_NOP_BENCH=2,
 VKB_ESC_PROBE_ARENA=3,
 VKB_ESC_SCANOUT_TEST=4,
 VKB_ESC_CURSOR_TEST=5
};
struct VkbHeader { uint32_t size; uint16_t major,minor; uint32_t op,flags; uint64_t epoch,cookie; };
struct Packet {
 VkbHeader h;
 uint64_t bar[3];
 uint32_t count,completed,gpu,caps,queues[2],capset,props;
 uint16_t subVendor,subSystem;
 uint32_t width,height,scanoutResId,activePrimaryResId,diagFlags;
 uint64_t scanoutVa;
};
static_assert(sizeof(VkbHeader)==32 && offsetof(VkbHeader,epoch)==16);
static_assert(sizeof(Packet)==120 && offsetof(Packet,subVendor)==88 && offsetof(Packet,scanoutVa)==112);
inline bool Golden(){
 wire::Header h{0x207,1,0x1122334455667788ULL,7,2,{}};
 const unsigned char bytes[]={7,2,0,0,1,0,0,0,0x88,0x77,0x66,0x55,0x44,0x33,0x22,0x11,7,0,0,0,2,0,0,0};
 for(unsigned i=0;i<sizeof h;i++) if(reinterpret_cast<unsigned char*>(&h)[i]!=bytes[i])return false;
 return true;
}
