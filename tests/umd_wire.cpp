#include "../umd11/protocol.h"
#define _Static_assert static_assert
#include <kbase_proto.h>
#undef _Static_assert
#define CHECK(T,N) static_assert(sizeof(csf::T)==sizeof(vkbase_ccmd_##N))
CHECK(Group,csg_create_req);
CHECK(Result,csg_create_rsp);
CHECK(Queue,queue_create_req);
CHECK(Bound,queue_create_rsp);
CHECK(Wait,queue_wait_req);
CHECK(Progress,queue_wait_rsp);
static_assert(sizeof(csf::SubmitOne)==sizeof(vkbase_ccmd_csf_submit_req)+sizeof(vkbase_csf_submit_entry));
static_assert(offsetof(csf::Group,streams)==offsetof(vkbase_ccmd_csg_create_req,cs_min));
static_assert(offsetof(csf::Bound,event)==offsetof(vkbase_ccmd_queue_create_rsp,seqno_gpu_va));
static_assert(VKBASE_CCMD_CSG_CREATE==10&&VKBASE_CCMD_CSG_DESTROY==11&&
 VKBASE_CCMD_QUEUE_CREATE==12&&VKBASE_CCMD_QUEUE_DESTROY==13&&
 VKBASE_CCMD_CSF_SUBMIT==14&&VKBASE_CCMD_QUEUE_WAIT==15);
int main(){}
