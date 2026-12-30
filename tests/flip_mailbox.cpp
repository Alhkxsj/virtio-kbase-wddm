#include <cassert>
#include <thread>
#include <atomic>
using LONG=int;
using LONGLONG=long long;
using HANDLE=void*;
using PVOID=void*;
static LONG InterlockedCompareExchange(volatile LONG* p,LONG v,LONG old){
 __atomic_compare_exchange_n(p,&old,v,false,__ATOMIC_SEQ_CST,__ATOMIC_SEQ_CST);
 return old;
}
static void InterlockedExchange(volatile LONG* p,LONG v){__atomic_exchange_n(p,v,__ATOMIC_SEQ_CST);}
static PVOID InterlockedExchangePointer(PVOID volatile* p,PVOID v){return __atomic_exchange_n(p,v,__ATOMIC_SEQ_CST);}
#include "../kmd/flip_mailbox.h"
int main(){
 FlipMailbox box{};
 int id[2]{};
 HANDLE token{};LONGLONG addr{};
 assert(!box.take(token,addr));
 assert(box.publish(id,1)&&box.publish(id+1,2));
 assert(box.take(token,addr)&&token==id+1&&addr==2);
 std::atomic<int> running{2};
 auto submit=[&](int i){
  for(int n=0;n<100000;n++)assert(box.publish(id+i,0x100000000LL+i));
  --running;
 };
 std::thread a(submit,0),b(submit,1);
 while(running){
  if(box.take(token,addr))assert((token==id&&addr==0x100000000LL)||(token==id+1&&addr==0x100000001LL));
 }
 a.join();b.join();
 box.clear();
 assert(!box.take(token,addr));
 for(auto& s:box.slots)assert(!s.busy);
}
