#include "vkb.h"
// All commands share the adapter transport lock. Never stage a 4 KiB
// request on the kernel stack, and never let users choose the context.
static bool Command(Adapter*a,u32 id,PUCHAR base,u32& seq,const void* req,u32 bytes,u32 off,u32 len){
 if(!base||!req||bytes<sizeof(Cmd)||bytes>kMaxRequest||(bytes&7)||(off&7)||
    off>kShmemBytes-sizeof(Shared)||len>kMaxResponse+sizeof(Reply)||
    len>kShmemBytes-sizeof(Shared)-off||(len&&len<4))return false;
 auto sh=(volatile Shared*)base;
 if(sh->offset!=sizeof(Shared))return false;
 auto& b=a->submit;
 b.prefix={{0x207,0,0,id},bytes,0};
 RtlCopyMemory(b.data,req,bytes);
 auto c=(Cmd*)b.data;
 if(c->len!=bytes||c->cmd>=24)return false;
 c->seqno=++seq;c->rsp_off=off;
 if(len){
  auto dst=base+sizeof(Shared)+off;
  RtlZeroMemory(dst,len);
  *(volatile u32*)dst=len;
 }
 KeMemoryBarrier();
 if(!Transfer(a,&b,sizeof(Pair)+bytes,0x1100))return false;
 KeMemoryBarrier();
 return sh->seq==seq;
}
bool Send(VkbDevice*d,const void* req,u32 bytes,void* out,u32 len,u32 off){
 if(len&&!out)return false;
 if(!Command(d->a,d->ctxId,d->shmemVa,d->seq,req,bytes,off,len))return false;
 if(len)RtlCopyMemory(out,d->shmemVa+sizeof(Shared)+off,len);
 return true;
}
static bool Properties(Adapter*a,u32 offset,VkbDevice*d=nullptr,VkbCtxInitPkt*out=nullptr){
 if(out&&!d)return false;
 auto base=d?d->shmemVa:a->bars[2].va;
 Props req{{1,sizeof(Props),0,0},4096,0xeb};
 constexpr u32 capacity=sizeof(Reply)+4096;
 if(!Command(a,d?d->ctxId:1,base,d?d->seq:a->seq,&req,sizeof req,offset,out?capacity:4096))return false;
 auto r=(Reply*)(base+sizeof(Shared)+offset);
 if(r->ret||!r->va||r->arena_size!=a->bars[2].size||r->len<sizeof(Reply)||
    r->len>(out?capacity:4096)||r->blob_size>r->len-sizeof(Reply))return false;
 if(!out){a->arenaGpuVa=r->va;a->info.props=r->blob_size;return true;}
 d->arenaGpuVa=r->va;
 out->ctxId=d->ctxId;out->gpuId=a->info.gpu;out->caps=r->caps;
 out->uapiMajor=r->major;out->uapiMinor=r->minor;out->arenaGpuVa=r->va;
 out->arenaSize=r->arena_size;out->vramSize=r->vram;
 RtlCopyMemory(out->csf,r->csf,sizeof r->csf);
 out->group=r->group;out->propsSize=r->blob_size;
 RtlCopyMemory(out->propsBlob,r+1,r->blob_size);
 return true;
}
static bool ResGetGpuVa(Adapter*a,u32 res,u64* off,u64* va,u64* size,VkbDevice*d=nullptr){
 ResGetGpuVaReq req{{18,sizeof(ResGetGpuVaReq),0,0},res,0};
 auto base=d?d->shmemVa:a->bars[2].va;
 if(!Command(a,d?d->ctxId:1,base,d?d->seq:a->seq,&req,sizeof req,0,sizeof(ResGetGpuVaRsp)))return false;
 auto r=(ResGetGpuVaRsp*)(base+sizeof(Shared));
 if(r->ret||!r->gpu_va||r->len!=sizeof(*r))return false;
 *off=r->arena_offset;*va=r->gpu_va;*size=r->size;return true;
}
bool ResourceVa(VkbDevice*d,u32 res,u64*off,u64*va,u64*size){
 return ResGetGpuVa(d->a,res,off,va,size,d);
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
 Cmd nop{0,sizeof(Cmd),0,0};
 return Command(a,1,a->bars[2].va,a->seq,&nop,sizeof nop,0,0);
}
void Close(Adapter*a){
 if(a->activePrimary){
  ApplyScanout(a,nullptr,false);
  SetActivePrimary(a,nullptr);
 }
 if(a->blob){
  Pair q{{0x209,0,0,1},1,0};Transfer(a,&q,sizeof q,0x1100);
  q.h.type=0x102;Transfer(a,&q,sizeof q,0x1100);
 }
 Header h{0x201,0,0,1};Transfer(a,&h,sizeof h,0x1100);
}

void ReleaseHost(VkbDevice*d){
 if(!d->ctxId)return;
 auto a=d->a;
 if(a->online&&!a->fault){
  if(d->shmemResId){
   Pair q{{0x209,0,0,d->ctxId},d->shmemResId,0};
   if(d->ctxReady)Transfer(a,&q,sizeof q,0x1100);
   q.h.type=0x102;Transfer(a,&q,sizeof q,0x1100);
  }
  Header h{0x201,0,0,d->ctxId};Transfer(a,&h,sizeof h,0x1100);
 }
 a->shmemSlotMask[d->shmemSlot/32]&=~(1u<<(d->shmemSlot%32));
 d->shmemVa=nullptr;d->ctxReady=false;
 d->ctxId=d->shmemResId=d->shmemSlot=d->seq=0;
}
bool InitHost(VkbDevice*d,VkbCtxInitPkt*out){
 auto a=d->a;
 if(d->ctxReady)return Properties(a,0,d,out);
 u32 slot=1;
 while(slot<64&&(a->shmemSlotMask[slot/32]&(1u<<(slot%32))))slot++;
 if(slot==64||a->bars[2].size<kArenaBase+kShmemBytes)return false;
 u32 id=InterlockedIncrement(&a->nextCtxId);
 if(id<2)return false;
 Context ctx{{0x200,0,0,id},3,6,"vkb"};
 if(!Transfer(a,&ctx,sizeof ctx,0x1100))return false;
 d->ctxId=id;d->shmemSlot=slot;d->shmemOff=u64(slot)*kShmemBytes;
 a->shmemSlotMask[slot/32]|=1u<<(slot%32);
 d->shmemVa=a->bars[2].va+d->shmemOff;
 RtlZeroMemory(d->shmemVa,kShmemBytes);
 u32 res=InterlockedIncrement(&a->nextResId);
 Blob b{{0x10c,0,0,id},res,2,1,0,0,kShmemBytes};
 if(Transfer(a,&b,sizeof b,0x1100)){
  d->shmemResId=res;
  Map m{{0x208,0,0,id},res,0,d->shmemOff};
  d->ctxReady=Transfer(a,&m,sizeof m,0x1106);
  if(d->ctxReady&&Properties(a,0,d,out))return true;
 }
 ReleaseHost(d);return false;
}
