#pragma once
#include "../include/vkb_abi.h"
#include <cstring>
#include "protocol.h"
namespace csf {
using namespace wire;
struct Channel {
 HANDLE adapter,device;
 PFND3DDDI_ESCAPECB escape;
 u32 group=0,queue=0;
 u64 target=0;
 u32 scratch=0;
 template<class T> bool call(UINT op,T& p){
  p.h.size=sizeof p;p.h.major=1;p.h.op=op;
  D3DDDICB_ESCAPE e{};e.hDevice=device;e.pPrivateDriverData=&p;e.PrivateDriverDataSize=sizeof p;
  return SUCCEEDED(escape(adapter,&e));
 }
 template<class T> bool send(const T& req,void* reply=nullptr,UINT n=0){
  static_assert(sizeof(T)<=VKB_REQ_MAX);
  VkbCcmdSubmitPkt p{};p.reqLen=sizeof req;p.rspLen=n;p.flags=n?VKB_SUBMIT_SYNC_RSP:0;
  std::memcpy(p.reqData,&req,sizeof req);
  if(n>sizeof p.rspData||!call(VKB_ESC_CCMD_SUBMIT,p)||p.status)return false;
  if(n)std::memcpy(reply,p.rspData,n);
  return true;
 }
 bool start(u64 arena){
  Reply props{};
  if(!send(Cmd{0,16,0,0})||!send(Props{{1,24,0,0},0,0xeb},&props,sizeof props)||
     props.ret||props.va!=arena)return false;
  BoAllocRsp bo{};
  if(!send(BoAllocReq{{5,32,0,0},65536,kBoFlagScanoutDmaHeap,0},&bo,sizeof bo)||bo.ret||!bo.bo_id)return false;
  scratch=bo.bo_id;
  if(!bo.gpu_va)return false;
  Group g{};g.hdr={10,sizeof g,0,0};g.tiler=g.fragment=g.compute=~0ull;
  g.streams=g.tmax=g.fmax=g.cmax=1;g.priority=1;
  Result r{};
  if(!send(g,&r,sizeof r)||r.ret||!r.id)return false;
  group=r.id;
  Bound b{};
  if(!send(Queue{{12,sizeof(Queue),0,0},group,0,65536,1,{}},&b,sizeof b)||b.result.ret)return false;
  queue=b.result.id;
  return queue&&queue<=64&&b.ring&&b.event;
 }
 // Only a compiler-owned type may instantiate this path in Phase 3C.
 // No DDI, escape payload or shader bytecode is accepted as an instruction stream.
 template<class Compiler> bool submit(const typename Compiler::VerifiedBatch& batch){
  const auto bytes=batch.size();
  if(!queue||!bytes||bytes%8||bytes>VKB_REQ_MAX-sizeof(SubmitOne)||target==UINT64_MAX)return false;
  VkbCcmdSubmitPkt p{};
  p.reqLen=UINT(sizeof(SubmitOne)+bytes);p.rspLen=sizeof(ScanoutBindRsp);p.flags=VKB_SUBMIT_SYNC_RSP;
  SubmitOne req{{14,p.reqLen,0,0},0,1,queue,0,UINT(bytes),0,target+1};
  std::memcpy(p.reqData,&req,sizeof req);
  std::memcpy(p.reqData+sizeof req,batch.data(),bytes);
  if(!call(VKB_ESC_CCMD_SUBMIT,p)||p.status)return false;
  ScanoutBindRsp reply{};std::memcpy(&reply,p.rspData,sizeof reply);
  if(reply.ret)return false;
  ++target;return true;
 }
 bool flush(){
  VkbShmemPollPkt p{};p.waitSlot=static_cast<u32>(VKB_POLL_SNAPSHOT);
  if(!queue||!call(VKB_ESC_SHMEM_POLL,p)||p.status)return false;
  if(p.queueSeqno[queue-1]>=target)return true;
  Progress r{};
  return send(Wait{{15,sizeof(Wait),0,0},queue,0,target,1000000000},&r,sizeof r)&&!r.ret&&r.current>=target;
 }
 bool stop(){
  bool ok=true;
  if(queue)ok=send(BoFreeReq{{13,24,0,0},queue,0});
  if(group)ok=send(BoFreeReq{{11,24,0,0},group,0})&&ok;
  if(scratch)ok=send(BoFreeReq{{6,24,0,0},scratch,0})&&ok;
  scratch=group=queue=0;return ok;
 }
};
}
