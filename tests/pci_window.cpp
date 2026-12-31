#include <cassert>
#include "../kmd/pci_window.h"
int main(){
 constexpr auto lo=0x400000000ull,hi=0x500000000ull,mib=1ull<<20;
 for(unsigned n=0;n<=4096;n++){
  auto bytes=n*mib;
  bool allowed=n==256||n==512||n==1024;
  assert(ValidPciWindow(4,lo,bytes)==allowed);
  assert(ValidPciWindow(4,hi-bytes,bytes)==allowed);
  assert(!ValidPciWindow(4,lo+4096,bytes));
  assert(!ValidPciWindow(4,hi,bytes));
  assert(!ValidPciWindow(4,lo-mib,bytes));
  assert(!ValidPciWindow(4,0ull-bytes,bytes));
  assert(!ValidPciWindow(4,lo,(1ull<<32)+bytes));
 }
 assert(ValidPciWindow(1,0x10000000,4096));
 assert(ValidPciWindow(2,0x3dffc000,16384));
 assert(!ValidPciWindow(1,0x10000000,16384));
 assert(!ValidPciWindow(2,0x3e000000,16384));
 assert(!ValidPciWindow(2,0x10001000,16384));
 assert(!ValidPciWindow(3,lo,256*mib));
}
