#pragma once
// BAR1 and BAR2 are fixed MMIO. BAR4 is a single shared RAM slot, never
// probe it by writing PCI configuration or touching an unverified address.
inline bool ValidPciWindow(unsigned bar,unsigned long long base,unsigned long long bytes){
 if(bar==1||bar==2){
  if(bytes!=(bar==1?4096u:16384u))return false;
  return base>=0x10000000ull&&base<=0x3e000000ull-bytes&&base%bytes==0;
 }
 if(bar!=4||(bytes!=(256ull<<20)&&bytes!=(512ull<<20)&&bytes!=(1024ull<<20)))return false;
 return base>=0x400000000ull&&base<=0x500000000ull-bytes&&base%bytes==0;
}
