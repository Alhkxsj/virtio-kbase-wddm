#include "../include/vkb_abi.h"
#ifdef HOST_CHECK
#define _Static_assert static_assert
#include <kbase_proto.h>
#include <linux/virtio_gpu.h>
#define SAME(A,B,F) static_assert(sizeof(wire::A)==sizeof(B) && offsetof(wire::A,F)==offsetof(B,F))
SAME(Cap,vkbase_capset,gpu_id);
SAME(Cap,vkbase_capset,arena_size);
SAME(Shared,vkbase_shmem,fast_ring);
SAME(Shared,vkbase_shmem,queue_seqno);
SAME(Cmd,vdrm_ccmd_req,rsp_off);
SAME(Props,vkbase_ccmd_get_props_req,guest_caps);
SAME(Reply,vkbase_ccmd_get_props_rsp,blob_size);
SAME(Blob,virtio_gpu_resource_create_blob,blob_id);
SAME(Map,virtio_gpu_resource_map_blob,offset);
SAME(DisplayInfo,virtio_gpu_resp_display_info,pmodes);
SAME(SetScanoutBlob,virtio_gpu_set_scanout_blob,strides);
SAME(SetScanoutBlob,virtio_gpu_set_scanout_blob,offsets);
SAME(ResourceFlush,virtio_gpu_resource_flush,resource_id);
SAME(UpdateCursor,virtio_gpu_update_cursor,hot_x);
SAME(BoAllocReq,vkbase_ccmd_bo_alloc_req,mem_group);
SAME(BoAllocRsp,vkbase_ccmd_bo_alloc_rsp,gpu_va);
SAME(BoFreeReq,vkbase_ccmd_bo_free_req,bo_id);
SAME(ScanoutBindReq,vkbase_ccmd_scanout_bind_req,modifier);
SAME(ScanoutBindRsp,vkbase_ccmd_scanout_bind_rsp,ret);
SAME(ResGetGpuVaReq,vkbase_ccmd_res_get_gpu_va_req,res_id);
SAME(ResGetGpuVaRsp,vkbase_ccmd_res_get_gpu_va_rsp,gpu_va);
static_assert(VIRTGPU_DRM_CONTEXT_KBASE==6 && VKBASE_CCMD_GET_PROPS==1 && VKBASE_CCMD_NOP==0 && VKBASE_REQUIRED_CAPS==0xeb);
static_assert(VKBASE_CCMD_BO_ALLOC==5 && VKBASE_CCMD_BO_FREE==6 && VKBASE_CCMD_SCANOUT_BIND==17 && VKBASE_CCMD_RES_GET_GPU_VA==18);
static_assert(VKBASE_BLOB_ID_DMA_HEAP==wire::kBlobIdDmaHeap && VKBASE_BO_FLAG_SCANOUT_DMAHEAP==wire::kBoFlagScanoutDmaHeap);
static_assert(VIRTIO_GPU_CMD_SET_SCANOUT_BLOB==0x10d && VIRTIO_GPU_CMD_RESOURCE_FLUSH==0x104 && VIRTIO_GPU_CMD_MOVE_CURSOR==0x301);
#endif
int main(){return Golden()?0:1;}
