// Optional live Linux test of the same Vulkan calls and readbacks as vkbdiag.
// Link with -l:libvulkan.so.1 and run on a Mali device with Vulkan 1.4.
#include "../tools/vkbdiag/panvk_test.h"
#include <cstdlib>
extern "C" panvk::Proc vkGetInstanceProcAddr(panvk::VkInstance,const char*);
int main(int argc,char** argv){
 char* end=nullptr;
 const long rounds=argc==2?std::strtol(argv[1],&end,10):1;
 if(argc>2||rounds<1||rounds>10000||(end&&*end))return 2;
 for(long i=0;i<rounds;i++){
  try{
   panvk::Probe p;
   p.get=vkGetInstanceProcAddr;
   p.init();
   if(!i)std::printf("Device: %.256s\n",p.props.deviceName);
   p.compute();
   p.render();
  }catch(panvk::Failure f){
   std::fprintf(stderr,"round %ld: %s failed (%d)\n",i+1,f.step,f.result);
   return 1;
  }
 }
 std::printf("%ld rounds passed: compute and RGBA readback\n",rounds);
}
