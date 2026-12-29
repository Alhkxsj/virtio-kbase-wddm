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
static_assert(VIRTGPU_DRM_CONTEXT_KBASE==6 && VKBASE_CCMD_GET_PROPS==1 && VKBASE_CCMD_NOP==0 && VKBASE_REQUIRED_CAPS==0xeb);
#endif
int main(){return Golden()?0:1;}
