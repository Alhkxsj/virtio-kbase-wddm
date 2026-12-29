#include "vkb.h"
static bool Properties(Adapter*a,u32 offset){
 auto p=a->bars[2].va;
 auto shared=(volatile Shared*)p;
 if(shared->offset!=sizeof(Shared)||offset>kShmemBytes-sizeof(Shared)-4096)return false;
 auto rsp=(volatile Reply*)(p+sizeof(Shared)+offset);
 rsp->len=4096;rsp->ret=-1;
 Submit cmd{};cmd.prefix.h.type=0x207;cmd.prefix.h.ctx=1;cmd.prefix.a=24;
 cmd.request={{1,24,++a->seq,offset},4000,0xeb};
 KeMemoryBarrier();
 if(!Transfer(a,&cmd,sizeof cmd,0x1100))return false;
 KeMemoryBarrier();
 if(shared->seq!=a->seq||rsp->ret||rsp->arena_size!=a->bars[2].size||
 rsp->len<72||rsp->len>4096||rsp->blob_size>rsp->len-72)return false;
 a->arenaGpuVa=rsp->va;
 a->info.props=rsp->blob_size;
 return true;
}
static bool ResGetGpuVa(Adapter*a,u32 resId,u64* outOff,u64* outVa,u64* outSize){
 auto p=a->bars[2].va;
 auto shared=(volatile Shared*)p;
 auto rsp=(volatile ResGetGpuVaRsp*)(p+sizeof(Shared));
 rsp->len=sizeof(ResGetGpuVaRsp);rsp->ret=-1;rsp->arena_offset=0;rsp->gpu_va=0;rsp->size=0;
 SubmitResGpuVa cmd{};
 cmd.prefix.h.type=0x207;cmd.prefix.h.ctx=1;cmd.prefix.a=sizeof(ResGetGpuVaReq);
 cmd.request={{18,sizeof(ResGetGpuVaReq),++a->seq,0},resId,0};
 KeMemoryBarrier();
 if(!Transfer(a,&cmd,sizeof cmd,0x1100))return false;
 KeMemoryBarrier();
 if(shared->seq!=a->seq||rsp->ret)return false;
 if(outOff)*outOff=rsp->arena_offset;
 if(outVa)*outVa=rsp->gpu_va;
 if(outSize)*outSize=rsp->size;
 return true;
}
bool Probe(Adapter*a){
 // Verify shmem head/tail isolation AND tail-page Arena BAR4 mapping -> Mali GPU VA.
 auto p=a->bars[2].va;
 u32 shmemTail=kShmemBytes-4096-sizeof(Shared);
 if(!Properties(a,shmemTail))return false;
 auto tail=(volatile Reply*)(p+kShmemBytes-4096);
 auto bytes=tail->blob_size;
 if(!Properties(a,0)||tail->blob_size!=bytes||tail->ret!=0)return false;

 const u32 probeRes=2;
 u64 tailOff=u64(a->bars[2].size)-4096ull;
 Blob b{{0x10c,0,0,1},probeRes,2,1,0,probeRes,4096};
 if(!Transfer(a,&b,sizeof b,0x1100))return false;
 Map m{{0x208,0,0,1},probeRes,0,tailOff};
 bool ok=Transfer(a,&m,sizeof m,0x1106);
 if(ok){
  u64 gotOff=0,gotVa=0,gotSz=0;
  ok=ResGetGpuVa(a,probeRes,&gotOff,&gotVa,&gotSz)&&
     gotOff==tailOff&&gotSz==4096&&
     a->arenaGpuVa!=0&&gotVa==a->arenaGpuVa+tailOff;
  if(ok){
   auto tailPage=(volatile u64*)(p+tailOff);
   u64 saved=*tailPage;
   *tailPage=0x564B425441494C31ULL;
   KeMemoryBarrier();
   ok=(*tailPage==0x564B425441494C31ULL);
   *tailPage=saved;
  }
  Pair u{{0x209,0,0,1},probeRes,0};Transfer(a,&u,sizeof u,0x1100);
 }
 Pair unref{{0x102,0,0,1},probeRes,0};Transfer(a,&unref,sizeof unref,0x1100);
 return ok;
}
bool Open(Adapter*a){
 Header display{0x100};
 if(!Transfer(a,&display,sizeof display,0x1101)||a->q[0].length<sizeof(DisplayInfo))return false;
 auto* di=(const DisplayInfo*)(a->q[0].data+16384);
 u32 w=di->pmodes[0].enabled&&di->pmodes[0].r.w>=640&&di->pmodes[0].r.w<=4096?di->pmodes[0].r.w:1280u;
 u32 h=di->pmodes[0].enabled&&di->pmodes[0].r.h>=480&&di->pmodes[0].r.h<=2160?di->pmodes[0].r.h:720u;
 a->dispW=w;a->dispH=h;
 a->info.width=w;a->info.height=h;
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
 Blob b{{0x10c,0,0,1},1,2,1,0,0,kShmemBytes};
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
 if(a->activePrimary){
  ApplyScanout(a,nullptr,false);
  a->activePrimary=nullptr;
 }
 if(a->blob){
  Pair q{{0x209,0,0,1},1,0};Transfer(a,&q,sizeof q,0x1100);
  q.h.type=0x102;Transfer(a,&q,sizeof q,0x1100);
 }
 Header h{0x201,0,0,1};Transfer(a,&h,sizeof h,0x1100);
}
