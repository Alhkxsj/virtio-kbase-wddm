#include "../tools/vkbdiag/panvk_test.h"
#include <cassert>
int main(){
 using namespace panvk;
 static_assert(sizeof(VkPhysicalDeviceProperties)==824);
 static_assert(sizeof(VkPhysicalDeviceMemoryProperties)==520);
 static_assert(sizeof(VkComputePipelineCreateInfo)==96);
 static_assert(sizeof(VkGraphicsPipelineCreateInfo)==144);
 static_assert(sizeof(VkQueueFamilyProperties)==24);
 static_assert(sizeof(VkPipelineColorBlendStateCreateInfo)==56);
 static_assert(sizeof(VkPipelineRasterizationStateCreateInfo)==64);
 static_assert(sizeof(VkImageMemoryBarrier)==72);
 static_assert(sizeof(VkBufferImageCopy)==56);
 assert(vertShader[0]==0x07230203&&fragShader[0]==0x07230203);
 assert(computeShader[0]==0x07230203&&computeShader[1]==0x10000);
 Probe p;
 p.get=[](VkInstance,const char*)->Proc{return nullptr;};
 try{p.init();return 1;}catch(Failure f){assert(!strcmp(f.step,"vkEnumerateInstanceVersion"));}
}
