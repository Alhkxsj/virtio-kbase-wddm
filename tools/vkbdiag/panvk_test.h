#pragma once
#include "panvk_abi.h"
#include <cstdio>
#include <cstring>
#include <chrono>
#include <vector>
#include <functional>
#include <iterator>
#include <string>
namespace panvk {
#include "panvk_spv.h"
#include "panvk_vert_spv.h"
#include "panvk_frag_spv.h"
using Gipa=Proc(*)(VkInstance,const char*);
using Gdpa=Proc(*)(VkDevice,const char*);
constexpr uint32_t api14=(1u<<22)|(4u<<12);
struct Failure {const char* step;int result;};
struct Probe {
 Gipa get{};
 Gdpa deviceProc{};
 VkInstance instance{};
 VkPhysicalDevice gpu{};
 VkDevice device{};
 VkQueue queue{};
 uint32_t family=0;
 VkCommandPool pool{};
 VkPhysicalDeviceMemoryProperties memory{};
 std::vector<std::function<void()>> cleanup;
 const char* step="init";
 ~Probe(){while(!cleanup.empty()){cleanup.back()();cleanup.pop_back();}}
 template<class T> T fn(const char* name){
  step=name;
  fprintf(stderr,"%s\n",name);fflush(stderr);
  Proc addr=deviceProc?deviceProc(device,name):get(instance,name);
  if(!addr)throw Failure{name,-7};
  T f;memcpy(&f,&addr,sizeof f);return f;
 }
 void check(VkResult r){if(r)throw Failure{step,r};}
#define VK(n) fn<PFN_vk##n>("vk" #n)
#define OWN(n,x) do{auto destroy=VK(Destroy##n);cleanup.emplace_back([this,destroy,x]{destroy(device,x,nullptr);});}while(0)
 uint32_t gpuIndex=0;
 void init(bool wsi=false, const uint64_t* requiredLuid=nullptr){
  uint32_t api=0;check(VK(EnumerateInstanceVersion)(&api));
  if(api<api14)throw Failure{"instance-version",-9};
  VkApplicationInfo app{};app.pApplicationName="vkbdiag";app.apiVersion=api14;
  VkInstanceCreateInfo ic{};ic.sType=1;ic.pApplicationInfo=&app;
  const char* extensions[]={"VK_KHR_surface","VK_KHR_win32_surface"};
  if(wsi){ic.enabledExtensionCount=2;ic.ppEnabledExtensionNames=extensions;}
  check(VK(CreateInstance)(&ic,nullptr,&instance));
  auto end=VK(DestroyInstance);cleanup.emplace_back([this,end]{end(instance,nullptr);});
  uint32_t count=0;check(VK(EnumeratePhysicalDevices)(instance,&count,nullptr));
  if(!count)throw Failure{"no-device",-3};
  std::vector<VkPhysicalDevice> list(count);
  check(VK(EnumeratePhysicalDevices)(instance,&count,list.data()));
  for(gpuIndex=0;gpuIndex<count;gpuIndex++){
   auto physical=list[gpuIndex];
   VkPhysicalDeviceProperties p{};VK(GetPhysicalDeviceProperties)(physical,&p);
   props=p;
   if(p.vendorID!=0x13b5)continue;
   if(requiredLuid){
    struct DeviceId {
     uint32_t type;
     void* next;
     uint8_t deviceUUID[16],driverUUID[16];
     uint64_t luid;
     uint32_t nodeMask,valid;
    } id{};
    id.type=1000071004;
    struct Properties2 {
     uint32_t type;
     void* next;
     VkPhysicalDeviceProperties properties;
    } properties{1000059001,&id,{}};
    static_assert(sizeof(DeviceId)==64 && sizeof(Properties2)==840);
    fn<void(*)(VkPhysicalDevice,Properties2*)>("vkGetPhysicalDeviceProperties2")(physical,&properties);
    if(!id.valid||id.luid!=*requiredLuid||id.nodeMask!=1||!strstr(p.deviceName,"G925"))continue;
   }
   gpu=physical;
   break;
  }
  if(!gpu&&requiredLuid)throw Failure{"G925-LUID-nodeMask",-3};
  if(!gpu||props.apiVersion<api14)throw Failure{"Mali-Vulkan-1.4",-9};
  auto queryFamilies=VK(GetPhysicalDeviceQueueFamilyProperties);
  uint32_t families=0;
  queryFamilies(gpu,&families,nullptr);
  std::vector<VkQueueFamilyProperties> available(families);
  if(families)queryFamilies(gpu,&families,available.data());
  for(family=0;family<families;family++){
   const auto& entry=available[family];
   if(entry.queueCount&&(entry.queueFlags&3u)==3u)break;
  }
  if(family==families)throw Failure{"graphics-compute-queue",-8};
  float priority=1;
  VkDeviceQueueCreateInfo q{};q.sType=2;q.queueFamilyIndex=family;q.queueCount=1;q.pQueuePriorities=&priority;
  VkDeviceCreateInfo dc{};dc.sType=3;dc.queueCreateInfoCount=1;dc.pQueueCreateInfos=&q;
  const char* swapchain="VK_KHR_swapchain";
  if(wsi){dc.enabledExtensionCount=1;dc.ppEnabledExtensionNames=&swapchain;}
  check(VK(CreateDevice)(gpu,&dc,nullptr,&device));
  auto close=VK(DestroyDevice);cleanup.emplace_back([this,close]{close(device,nullptr);});
  VK(GetPhysicalDeviceMemoryProperties)(gpu,&memory);
  deviceProc=fn<Gdpa>("vkGetDeviceProcAddr");
  VK(GetDeviceQueue)(device,family,0,&queue);
  if(!queue)throw Failure{"device-queue",-3};
  VkCommandPoolCreateInfo pc{};pc.sType=39;pc.queueFamilyIndex=family;
  check(VK(CreateCommandPool)(device,&pc,nullptr,&pool));
  auto release=VK(DestroyCommandPool);cleanup.emplace_back([this,release]{release(device,pool,nullptr);});
 }
 VkPhysicalDeviceProperties props{};
 VkDeviceMemory allocate(const VkMemoryRequirements& req,uint32_t flags,size_t before){
  if(memory.memoryTypeCount>std::size(memory.memoryTypes))throw Failure{"memory-type-count",-8};
  for(uint32_t i=0;i<memory.memoryTypeCount;i++){
   if(!(req.memoryTypeBits&(1u<<i))||(memory.memoryTypes[i].propertyFlags&flags)!=flags)continue;
   VkMemoryAllocateInfo a{};a.sType=5;a.allocationSize=req.size;a.memoryTypeIndex=i;
   VkDeviceMemory m{};check(VK(AllocateMemory)(device,&a,nullptr,&m));
   auto release=VK(FreeMemory);
   cleanup.insert(cleanup.begin()+static_cast<ptrdiff_t>(before),[this,m,release]{release(device,m,nullptr);});
   fprintf(stderr,"memory type=%u flags=%x\n",i,memory.memoryTypes[i].propertyFlags);
   return m;
  }
  throw Failure{"memory-type",-8};
 }
 struct Buffer {VkBuffer handle;void* data;};
 Buffer buffer(uint32_t bytes,uint32_t usage){
  VkBufferCreateInfo ci{};ci.sType=12;ci.size=bytes;ci.usage=usage;
  VkBuffer b{};check(VK(CreateBuffer)(device,&ci,nullptr,&b));
  auto pos=cleanup.size();OWN(Buffer,b);
  VkMemoryRequirements req{};VK(GetBufferMemoryRequirements)(device,b,&req);
  auto m=allocate(req,6,pos);check(VK(BindBufferMemory)(device,b,m,0));
  void* ptr=nullptr;check(VK(MapMemory)(device,m,0,bytes,0,&ptr));
  auto unmap=VK(UnmapMemory);cleanup.emplace_back([this,m,unmap]{unmap(device,m);});
  return {b,ptr};
 }
 VkCommandBuffer begin(){
  VkCommandBufferAllocateInfo a{};a.sType=40;a.commandPool=pool;a.commandBufferCount=1;
  VkCommandBuffer cmd{};check(VK(AllocateCommandBuffers)(device,&a,&cmd));
  VkCommandBufferBeginInfo b{};b.sType=42;b.flags=1;check(VK(BeginCommandBuffer)(cmd,&b));return cmd;
 }
 void submit(VkCommandBuffer cmd,uint32_t stage,uint32_t access){
  VkMemoryBarrier m{};m.sType=46;m.srcAccessMask=access;m.dstAccessMask=0x2000;
  VK(CmdPipelineBarrier)(cmd,stage,0x4000,0,1,&m,0,nullptr,0,nullptr);
  check(VK(EndCommandBuffer)(cmd));
  VkSubmitInfo s{};s.sType=4;s.commandBufferCount=1;s.pCommandBuffers=&cmd;
  check(VK(QueueSubmit)(queue,1,&s,nullptr));check(VK(QueueWaitIdle)(queue));
 }
 void compute(){
  auto b=buffer(1024,0x20);auto data=static_cast<uint32_t*>(b.data);
  for(uint32_t i=0;i<256;i++)data[i]=i;
  VkDescriptorSetLayoutBinding binding{0,7,1,32,nullptr};
  VkDescriptorSetLayoutCreateInfo li{};li.sType=32;li.bindingCount=1;li.pBindings=&binding;
  VkDescriptorSetLayout setLayout{};check(VK(CreateDescriptorSetLayout)(device,&li,nullptr,&setLayout));OWN(DescriptorSetLayout,setLayout);
  VkPipelineLayoutCreateInfo pi{};pi.sType=30;pi.setLayoutCount=1;pi.pSetLayouts=&setLayout;
  VkPipelineLayout layout{};check(VK(CreatePipelineLayout)(device,&pi,nullptr,&layout));OWN(PipelineLayout,layout);
  VkShaderModuleCreateInfo si{};si.sType=16;si.codeSize=sizeof computeShader;si.pCode=computeShader;
  VkShaderModule shader{};check(VK(CreateShaderModule)(device,&si,nullptr,&shader));OWN(ShaderModule,shader);
  VkComputePipelineCreateInfo ci{};ci.sType=29;ci.stage.sType=18;ci.stage.stage=32;
  ci.stage.module=shader;ci.stage.pName="main";ci.layout=layout;ci.basePipelineIndex=-1;
  VkPipeline pipe{};check(VK(CreateComputePipelines)(device,nullptr,1,&ci,nullptr,&pipe));OWN(Pipeline,pipe);
  VkDescriptorPoolSize size{7,1};VkDescriptorPoolCreateInfo dp{};dp.sType=33;dp.maxSets=1;dp.poolSizeCount=1;dp.pPoolSizes=&size;
  VkDescriptorPool desc{};check(VK(CreateDescriptorPool)(device,&dp,nullptr,&desc));OWN(DescriptorPool,desc);
  VkDescriptorSetAllocateInfo ai{};ai.sType=34;ai.descriptorPool=desc;ai.descriptorSetCount=1;ai.pSetLayouts=&setLayout;
  VkDescriptorSet set{};check(VK(AllocateDescriptorSets)(device,&ai,&set));
  VkDescriptorBufferInfo bi{b.handle,0,1024};VkWriteDescriptorSet w{};w.sType=35;w.dstSet=set;w.descriptorCount=1;w.descriptorType=7;w.pBufferInfo=&bi;
  VK(UpdateDescriptorSets)(device,1,&w,0,nullptr);
  auto cmd=begin();VK(CmdBindPipeline)(cmd,1,pipe);
  VK(CmdBindDescriptorSets)(cmd,1,layout,0,1,&set,0,nullptr);
  VK(CmdDispatch)(cmd,4,1,1);submit(cmd,0x800,0x40);
  for(uint32_t i=0;i<256;i++)if(data[i]!=i*3+7){
   fprintf(stderr,"compute[%u]=%u expected=%u\n",i,data[i],i*3+7);throw Failure{"compute-readback",-1};
  }
 }
 VkPipeline drawPipeline(VkRenderPass pass,const VkExtent2D* window=nullptr){
  VkPipelineLayoutCreateInfo li{};li.sType=30;
  VkPipelineLayout layout{};
  check(VK(CreatePipelineLayout)(device,&li,nullptr,&layout));OWN(PipelineLayout,layout);
  VkPipelineShaderStageCreateInfo stages[2]{};
  for(unsigned i=0;i<2;i++){
   VkShaderModuleCreateInfo si{};si.sType=16;
   si.codeSize=i?sizeof fragShader:sizeof vertShader;
   si.pCode=i?fragShader:vertShader;
   VkShaderModule module{};
   check(VK(CreateShaderModule)(device,&si,nullptr,&module));OWN(ShaderModule,module);
   stages[i].sType=18;stages[i].stage=i?16u:1u;stages[i].module=module;stages[i].pName="main";
  }
  VkPipelineVertexInputStateCreateInfo vertex{};vertex.sType=19;
  VkPipelineInputAssemblyStateCreateInfo assembly{};assembly.sType=20;assembly.topology=3;
  // The offscreen reference covers the entire 32x32 scissor.
  VkViewport viewport{0,0,128,128,0,1};
  VkRect2D scissor{{16,16},{32,32}};
  if(window){
   const float width=float(window->width),height=float(window->height);
   viewport={width*.1f,height*.1f,width*.8f,height*.8f,0,1};
   scissor={{0,0},*window};
  }
  VkPipelineViewportStateCreateInfo views{};views.sType=22;
  views.viewportCount=views.scissorCount=1;views.pViewports=&viewport;views.pScissors=&scissor;
  VkPipelineRasterizationStateCreateInfo raster{};raster.sType=23;raster.lineWidth=1;
  VkPipelineMultisampleStateCreateInfo samples{};samples.sType=24;samples.rasterizationSamples=1;
  VkPipelineColorBlendAttachmentState color{};color.colorWriteMask=15;
  VkPipelineColorBlendStateCreateInfo blend{};blend.sType=26;blend.attachmentCount=1;blend.pAttachments=&color;
  VkGraphicsPipelineCreateInfo ci{};ci.sType=28;ci.stageCount=2;ci.pStages=stages;
  ci.pVertexInputState=&vertex;ci.pInputAssemblyState=&assembly;ci.pViewportState=&views;
  ci.pRasterizationState=&raster;ci.pMultisampleState=&samples;ci.pColorBlendState=&blend;
  ci.layout=layout;ci.renderPass=pass;ci.basePipelineIndex=-1;
  VkPipeline pipe{};
  check(VK(CreateGraphicsPipelines)(device,nullptr,1,&ci,nullptr,&pipe));OWN(Pipeline,pipe);
  return pipe;
 }
 VkRenderPass createPass(VkFormat format,VkImageLayout finalLayout){
  VkAttachmentDescription attachment{0,format,1,1,0,2,1,0,finalLayout};VkAttachmentReference ref{0,2};
  VkSubpassDescription sub{};sub.colorAttachmentCount=1;sub.pColorAttachments=&ref;
  VkRenderPassCreateInfo rp{};rp.sType=38;rp.attachmentCount=rp.subpassCount=1;rp.pAttachments=&attachment;rp.pSubpasses=&sub;
  VkRenderPass pass{};check(VK(CreateRenderPass)(device,&rp,nullptr,&pass));OWN(RenderPass,pass);
  return pass;
 }
 VkFramebuffer framebuffer(VkRenderPass pass,VkImage img,VkFormat format,VkExtent2D extent){
  VkImageViewCreateInfo vi{};vi.sType=15;vi.image=img;vi.viewType=1;vi.format=format;vi.subresourceRange={1,0,1,0,1};
  VkImageView view{};check(VK(CreateImageView)(device,&vi,nullptr,&view));OWN(ImageView,view);
  VkFramebufferCreateInfo fi{};fi.sType=37;fi.renderPass=pass;fi.attachmentCount=fi.layers=1;fi.pAttachments=&view;fi.width=extent.width;fi.height=extent.height;
  VkFramebuffer fb{};check(VK(CreateFramebuffer)(device,&fi,nullptr,&fb));OWN(Framebuffer,fb);
  return fb;
 }
 void draw(VkCommandBuffer cmd,VkRenderPass pass,VkFramebuffer fb,VkPipeline pipe,VkExtent2D extent){
  VkClearValue clear{};for(int i=0;i<4;i++)clear.color.float32[i]=float(i+1)*.25f;
  VkRenderPassBeginInfo info{};info.sType=43;info.renderPass=pass;info.framebuffer=fb;info.renderArea.extent=extent;
  info.clearValueCount=1;info.pClearValues=&clear;
  VK(CmdBeginRenderPass)(cmd,&info,0);
  VK(CmdBindPipeline)(cmd,0,pipe);
  VK(CmdDraw)(cmd,3,1,0,0);
  VK(CmdEndRenderPass)(cmd);
 }
 void render(){
  auto b=buffer(16384,2);memset(b.data,0,16384);
  VkImageCreateInfo ci{};ci.sType=14;ci.imageType=1;ci.format=37;ci.extent={64,64,1};
  ci.mipLevels=ci.arrayLayers=ci.samples=1;ci.usage=0x11;
  VkImage img{};check(VK(CreateImage)(device,&ci,nullptr,&img));auto pos=cleanup.size();OWN(Image,img);
  VkMemoryRequirements req{};VK(GetImageMemoryRequirements)(device,img,&req);
  auto m=allocate(req,0,pos);check(VK(BindImageMemory)(device,img,m,0));
  auto pass=createPass(ci.format,2);
  auto fb=framebuffer(pass,img,ci.format,{64,64});
  auto pipe=drawPipeline(pass);
  auto cmd=begin();
  draw(cmd,pass,fb,pipe,{64,64});
  VkImageMemoryBarrier barrier{};barrier.sType=45;barrier.srcAccessMask=0x100;barrier.dstAccessMask=0x800;
  barrier.oldLayout=2;barrier.newLayout=6;barrier.image=img;barrier.subresourceRange={1,0,1,0,1};
  barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=UINT32_MAX;
  VK(CmdPipelineBarrier)(cmd,0x400,0x1000,0,0,nullptr,0,nullptr,1,&barrier);
  VkBufferImageCopy copy{};copy.imageSubresource={1,0,0,1};copy.imageExtent=ci.extent;
  VK(CmdCopyImageToBuffer)(cmd,img,6,b.handle,1,&copy);submit(cmd,0x1000,0x1000);
  const int background[]={64,128,191,255},foreground[]={223,32,128,255};
  for(int i=0;i<16384;i++){
   const int x=i/4%64,y=i/256;
   const int* rgba=x>=16&&x<48&&y>=16&&y<48?foreground:background;
   int v=static_cast<uint8_t*>(b.data)[i];
   if(v<rgba[i%4]-1||v>rgba[i%4]+1){
    fprintf(stderr,"pixel[%d].%d=%d expected=%d\n",i/4,i%4,v,rgba[i%4]);throw Failure{"render-readback",-1};
   }
  }
 }
#undef OWN
#undef VK
};
#ifdef _WIN32
inline int run(const char* path){
 auto start=std::chrono::steady_clock::now();
 HMODULE module=nullptr;
 bool compute=false,render=false;
 Failure failure{"none",0};
 VkPhysicalDeviceProperties props{};
 try{
  std::wstring wide(strlen(path)+1,L'\0');
  if(!MultiByteToWideChar(CP_ACP,0,path,-1,wide.data(),int(wide.size())))throw Failure{"path",int(GetLastError())};
  module=LoadLibraryW(wide.c_str());
  if(!module)throw Failure{"LoadLibraryW",int(GetLastError())};
  auto addr=GetProcAddress(module,"vk_icdGetInstanceProcAddr");
  if(!addr)throw Failure{"vk_icdGetInstanceProcAddr",int(GetLastError())};
  Probe p;memcpy(&p.get,&addr,sizeof addr);
  try{p.init();}catch(...){props=p.props;throw;}
  props=p.props;
  p.compute();compute=true;
  p.render();render=true;
 }catch(const Failure& f){failure=f;}
 if(module)FreeLibrary(module);
 auto ms=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-start).count();
 std::string name;
 for(char c:props.deviceName){
  if(!c)break;
  if(c=='"'||c=='\\')name+='\\';
  name+=static_cast<unsigned char>(c)<32?'?':c;
 }
 auto api=props.apiVersion;
 printf("{\"panvk\":%s,\"device\":\"%s\",\"vendorID\":%u,\"deviceID\":%u,\"api\":\"%u.%u.%u\","
        "\"compute_ok\":%s,\"render_ok\":%s,\"step\":\"%s\",\"result\":%d,\"ms\":%lld}\n",
        render?"true":"false",name.c_str(),props.vendorID,props.deviceID,(api>>22)&127,(api>>12)&1023,api&4095,
        compute?"true":"false",render?"true":"false",failure.step,failure.result,static_cast<long long>(ms));
 return render?0:8;
}
#endif
}
