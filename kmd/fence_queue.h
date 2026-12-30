#pragma once
#include "../include/kbase_wire.h"
struct PendingFence { wire::u32 fenceId,node,engine; bool preempt; };
// All methods require fenceLock. One consumer owns notification order even
// when the same KDPC is queued again on a different processor.
struct FenceQueue {
 using Index=wire::u32;
 static constexpr Index capacity=256;
 PendingFence items[capacity];
 Index head,tail;
 bool draining,resetting;
 bool push(const PendingFence& item){
  const Index next=(tail+1)%capacity;
  if(resetting||next==head)return false;
  items[tail]=item;
  tail=next;
  return true;
 }
 bool start(){
  if(draining||resetting||head==tail)return false;
  draining=true;
  return true;
 }
 bool take(PendingFence& item){
  if(!draining||resetting||head==tail){draining=false;return false;}
  item=items[head];
  head=(head+1)%capacity;
  return true;
 }
 void clear(){head=tail=0;draining=resetting=false;}
};
