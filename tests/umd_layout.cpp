#include "../umd11/layout.h"
using umd::layout;
static_assert(layout(1280,720,false).bytes==3686400);
static_assert(layout(13,1,false).pitch==64);
static_assert(layout(4097,1,true).bytes==8192);
static_assert(!layout(UINT32_MAX,1,false).bytes);
static_assert(!layout(64,UINT32_MAX,false).bytes);
static_assert(!layout(0,1,true).bytes);

#include "../include/surface.h"
constexpr auto bgra=vkb::format(87),rgba=vkb::format(28);
static_assert(bgra.virtio==1&&bgra.fourcc==0x34325241);
static_assert(rgba.virtio==67&&rgba.fourcc==0x34324241);
static_assert(vkb::format(88).virtio==2&&!vkb::format(1).virtio);
static_assert(vkb::linear(13,2,64,87,128));
static_assert(!vkb::linear(13,2,64,87,127));
static_assert(!vkb::linear(13,2,51,87,128));
static_assert(!vkb::linear(13,2,54,87,128));
static_assert(!vkb::linear(UINT32_MAX,2,64,87,128));
static_assert(!vkb::linear(16,UINT32_MAX,64,87,128));
static_assert(!vkb::linear(16,16,64,0,4096));
static_assert(!vkb::linear(16,16,64,87,UINT64_MAX));
constexpr bool primary(){
 VkbAllocPriv v{};
 v.kind=VKB_ALLOC_SHARED_DMAHEAP;v.boFlags=VKB_BO_SCANOUT;v.primary=1;
 v.width=16;v.height=16;v.stride=64;v.format=87;v.boSize=4096;
 if(!vkb::valid(v))return false;
 v.vidPnSourceId=1;
 if(vkb::valid(v))return false;
 v.vidPnSourceId=0;v.fourcc=1;
 if(vkb::valid(v))return false;
 v.fourcc=0;v.kind=VKB_ALLOC_ARENA_BO;
 return !vkb::valid(v);
}
static_assert(primary());
int main(){}
