#pragma once
// DIRQL producers cannot wait for the worker. Publish token and address as
// one immutable packet. Only the thread removing a packet may recycle it.
struct FlipMailbox {
 struct Slot { volatile LONG busy; HANDLE token; LONGLONG address; };
 Slot slots[4];
 PVOID volatile pending;
 bool publish(HANDLE token,LONGLONG address){
  for(auto& slot:slots){
   if(InterlockedCompareExchange(&slot.busy,1,0))continue;
   slot.token=token;
   slot.address=address;
   release(InterlockedExchangePointer(&pending,&slot));
   return true;
  }
  return false;
 }
 static void release(PVOID p){
  if(p)InterlockedExchange(&static_cast<Slot*>(p)->busy,0);
 }
 void clear(){release(InterlockedExchangePointer(&pending,nullptr));}
 bool take(HANDLE& token,LONGLONG& address){
  auto* slot=static_cast<Slot*>(InterlockedExchangePointer(&pending,nullptr));
  if(!slot)return false;
  token=slot->token;
  address=slot->address;
  release(slot);
  return true;
 }
};
