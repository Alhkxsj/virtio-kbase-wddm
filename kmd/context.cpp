#include "vkb.h"
static bool Properties(Adapter*a,u32 offset){
 auto p=a->bars[2].va;
 auto shared=(volatile Shared*)p;
 if(shared->offset!=sizeof(Shared)||offset>a->bars[2].size-sizeof(Shared)-4096)return false;
 auto rsp=(volatile Reply*)(p+sizeof(Shared)+offset);
 rsp->len=4096;rsp->ret=-1;
 Submit cmd{};cmd.prefix.h.type=0x207;cmd.prefix.h.ctx=1;cmd.prefix.a=24;
 cmd.request={{1,24,++a->seq,offset},4000,0xeb};
 KeMemoryBarrier();
 if(!Transfer(a,&cmd,sizeof cmd,0x1100))return false;
 KeMemoryBarrier();
 if(shared->seq!=a->seq||rsp->ret||rsp->arena_size!=a->bars[2].size||
 rsp->len<72||rsp->len>4096||rsp->blob_size>rsp->len-72)return false;
 a->info.props=rsp->blob_size;
 return true;
}
bool Probe(Adapter*a){
 // Only the private diagnostic context exists. Host writes seq at the
 // first page and GET_PROPS at the last page of the same exclusive blob.
 auto p=a->bars[2].va;
 if(!Properties(a,a->bars[2].size-4096-sizeof(Shared)))return false;
 auto tail=(volatile Reply*)(p+a->bars[2].size-4096);
 auto bytes=tail->blob_size;
 return Properties(a,0)&&tail->blob_size==bytes&&tail->ret==0;
}
bool Open(Adapter*a){
 Header display{0x100};
 if(!Transfer(a,&display,sizeof display,0x1101)||a->q[0].length<408)return false;
 Pair query{{0x108},0,0};
 auto p=a->q[0].data+16384+24;
 if(!Transfer(a,&query,sizeof query,0x1102)||a->q[0].length<40||
 ((u32*)p)[0]!=6||((u32*)p)[2]!=sizeof(Drm))return false;
 query={{0x109},6,0};
 if(!Transfer(a,&query,sizeof query,0x1103)||a->q[0].length<88)return false;
 auto d=(Drm*)p;
 if(d->version!=1||d->context!=6||d->kbase.proto_version!=1||d->kbase.arena_size!=a->bars[2].size)return false;
 a->info.gpu=d->kbase.gpu_id;a->info.caps=d->kbase.caps;a->info.capset=6;
 Context ctx{{0x200,0,0,1},3,6,"vkb"};
 if(!Transfer(a,&ctx,sizeof ctx,0x1100))return false;
 a->context=true;
 Blob b{{0x10c,0,0,1},1,2,1,0,0,a->bars[2].size};
 if(!Transfer(a,&b,sizeof b,0x1100))return false;
 a->blob=true;
 Map m{{0x208,0,0,1},1,0,0};
 return Transfer(a,&m,sizeof m,0x1106)&&Properties(a,0);
}
bool Nop(Adapter*a){
 Submit cmd{};cmd.prefix.h.type=0x207;cmd.prefix.h.ctx=1;cmd.prefix.a=16;
 cmd.request.hdr={0,16,++a->seq,0};
 return Transfer(a,&cmd,48,0x1100)&&((volatile Shared*)a->bars[2].va)->seq==a->seq;
}
void Close(Adapter*a){
 if(a->blob){
  Pair q{{0x209,0,0,1},1,0};Transfer(a,&q,sizeof q,0x1100);
  q.h.type=0x102;Transfer(a,&q,sizeof q,0x1100);
 }
 Header h{0x201,0,0,1};Transfer(a,&h,sizeof h,0x1100);
}
