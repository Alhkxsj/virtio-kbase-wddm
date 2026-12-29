#pragma once
#include "vkb_abi.h"

namespace vkb {
using namespace wire;

// DXGI and virtio-gpu use different number spaces for the same byte layout.
constexpr u32 bgra8=87,rgba8=28,bgrx8=88;
struct Format { u32 virtio,fourcc; };
constexpr Format format(u32 dxgi){
 switch(dxgi){
 case bgra8:return {kFmtB8G8R8A8,kFourccArgb8888};
 case bgrx8:return {kFmtB8G8R8X8,kFourccXrgb8888};
 case rgba8:return {67,0x34324241u};
 default:return {};
 }
}
constexpr bool linear(u32 width,u32 height,u32 pitch,u32 dxgi,u64 size){
 return width&&height&&width<=16384&&height<=16384&&format(dxgi).virtio&&
        pitch>=width*4&&!(pitch&3)&&u64(pitch)*height<=size&&size<=64ull*1024*1024;
}
constexpr bool valid(const VkbAllocPriv& v){
 return v.kind==VKB_ALLOC_SHARED_DMAHEAP&&v.boFlags==VKB_BO_SCANOUT&&
        !v.fourcc&&v.primary<=1&&(!v.primary||!v.vidPnSourceId)&&
        linear(v.width,v.height,v.stride,v.format,v.boSize);
}
constexpr bool valid(const VkbSurfacePkt& p){
 return p.hAllocation&&p.resId&&p.gpuVa&&p.primary<=1&&
        linear(p.width,p.height,p.stride,p.dxgiFormat,p.size);
}
}
