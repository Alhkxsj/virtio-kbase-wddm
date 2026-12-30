#include "vkb.h"
static bool Match(PCM_RESOURCE_LIST list,Region& b,u64 address,ULONG size){
 if(!address || address%size||address+size<address)return false;
 auto d=list->List;
 for(ULONG i=0;i<list->Count;i++){
  auto r=d->PartialResourceList.PartialDescriptors;
  for(ULONG j=0;j<d->PartialResourceList.Count;j++,r++){
   if(r->Type!=CmResourceTypeMemory && r->Type!=CmResourceTypeMemoryLarge)continue;
   u64 n=r->u.Memory.Length;
   if(r->Type==CmResourceTypeMemoryLarge){
    switch(r->Flags & CM_RESOURCE_MEMORY_LARGE){
     case CM_RESOURCE_MEMORY_LARGE_40:n<<=8;break;
     case CM_RESOURCE_MEMORY_LARGE_48:n<<=16;break;
     case CM_RESOURCE_MEMORY_LARGE_64:n<<=32;break;
     default:continue;
    }
   }
   if(n==size && u64(r->u.Memory.Start.QuadPart)==address){
    b.pa=r->u.Memory.Start;b.size=size;return true;
   }
  }
  d=(PCM_FULL_RESOURCE_DESCRIPTOR)r;
 }
 return false;
}
NTSTATUS Pci(Adapter* a){
 DXGK_DEVICE_INFO info{};
 auto& x=a->dx;
 auto fail=STATUS_DEVICE_CONFIGURATION_ERROR;
 if(!NT_SUCCESS(x.DxgkCbGetDeviceInformation(x.DeviceHandle,&info))||!info.TranslatedResourceList)return fail;
 PCI_COMMON_CONFIG cfg{};
 ULONG got=0;
 if(!NT_SUCCESS(x.DxgkCbReadDeviceSpace(x.DeviceHandle,DXGK_WHICHSPACE_CONFIG,&cfg,0,256,&got))||got!=256||
 cfg.VendorID!=0x1af4||cfg.DeviceID!=0x1050)return fail;
 a->info.subVendor=cfg.u.type0.SubVendorID;
 a->info.subSystem=cfg.u.type0.SubSystemID;
 // A generic virtio-gpu has the same device ID but no kbase arena contract.
 if(a->info.subVendor!=0x1af4||a->info.subSystem!=0x5061)return fail;
 auto b=cfg.u.type0.BaseAddresses;
 if((b[1]&7)||(b[2]&7)||(b[4]&15)!=12)return fail;
 u64 pa[]={b[1]&~15u,b[2]&~15u,(u64(b[5])<<32)|(b[4]&~15u)};
 ULONG sizes[]={4096,16384,256u<<20};
 for(int i=0;i<3;i++){
  if(i<2?(pa[i]<0x10000000||pa[i]+sizes[i]>0x3e000000):(pa[i]<0x400000000ull||pa[i]+sizes[i]>0x500000000ull))return fail;
  if(!Match(info.TranslatedResourceList,a->bars[i],pa[i],sizes[i]))return fail;
  a->info.bar[i]=pa[i];
 }
 UCHAR seen[256]={}; ULONG offsets[5]={};ULONG mask=0;
 auto p=(PUCHAR)&cfg;
 for(unsigned i=cfg.u.type0.CapabilitiesPtr;i;i=p[i+1]){
  if(i<64||i>252||i%4||seen[i]++)return fail;
  auto c=p+i;
  auto word=[&](int n){ULONG v;RtlCopyMemory(&v,c+n,4);return v;};
  if(c[0]==17){
   if(i>244||((c[2]|(c[3]<<8))&2047)|| (word(4)&7)!=1 || (word(8)&7)!=1||
      (word(4)&~7u)>4080||(word(8)&~7u)>4088)return fail;
   mask|=1;continue;
  }
  if(c[0]!=9)continue;
  unsigned t=c[3];
  if(t==0||t>8||(t>4&&t!=8))continue;
  if(c[2]<16||i+c[2]>256)return fail;
  if(t==8){
   if(c[2]<24||c[4]!=4||c[5]!=1||word(8)||word(12)!=sizes[2]||word(16)||word(20))return fail;
   mask|=32;continue;
  }
  if(c[4]!=2)continue;
  ULONG len=word(12),off=word(8);
  if(off%4||off>=sizes[1]||len>sizes[1]-off||len<(t==1?56u:t==4?16u:t==2?2u:1u))return fail;
  if(t==2){if(c[2]<20)return fail;a->stride=word(16);a->notifySize=len;}
  offsets[t]=off;mask|=1<<t;
 }
 if(mask!=63)return fail;
 for(int i=1;i<=2;i++){
  auto& r=a->bars[i];PVOID va=nullptr;
  auto s=x.DxgkCbMapMemory(x.DeviceHandle,r.pa,r.size,FALSE,FALSE,i==1?MmNonCached:MmCached,&va);
  if(!NT_SUCCESS(s))return s;
  r.va=(PUCHAR)va;
 }
 a->common=a->bars[1].va+offsets[1];a->notify=a->bars[1].va+offsets[2];a->config=a->bars[1].va+offsets[4];
 return STATUS_SUCCESS;
}
