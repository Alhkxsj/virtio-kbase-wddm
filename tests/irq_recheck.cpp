// Exercise the actual DPC body with a coalesced DIRQL wake during its last drain.
#include <cassert>
using PVOID=void*;
using ULONG=unsigned;
using PULONG=ULONG*;
using BOOLEAN=bool;
constexpr bool TRUE=true,FALSE=false;
constexpr int IO_NO_INCREMENT=0;
struct Adapter {
 int online=1,pending=0,flipPending=0,flipEvent=0;
 int q[2]{};
 ULONG regs[2]{};
 unsigned char* config=reinterpret_cast<unsigned char*>(regs);
 struct {
  int DeviceHandle=0,notifications=0;
  void DxgkCbQueueDpc(int){}
  void DxgkCbNotifyDpc(int){++notifications;}
 } dx;
};
int InterlockedExchange(int* p,int value){int old=*p;*p=value;return old;}
ULONG READ_REGISTER_ULONG(PULONG p){return *p;}
void Write32(unsigned char*,ULONG){}
void KeSetEvent(int* event,int,bool){++*event;}
void KeMemoryBarrier(){}
void Drain(Adapter* a,int& calls){
 if(++calls==2 && &calls==&a->q[1])a->flipPending=1;
}
#include <irq_body.inc>
int main(){
 Adapter a;
 assert(Isr(&a,0));
 Dpc(&a);
 assert(a.flipEvent==1 && !a.flipPending && a.dx.notifications==1);
 a.online=0;
 a.flipPending=1;
 assert(!Isr(&a,0));
 Dpc(&a);
 assert(a.flipEvent==1 && a.dx.notifications==2);
}
