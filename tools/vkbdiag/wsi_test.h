#pragma once
namespace panvk {
// Win64 Vulkan KHR ABI supplement to panvk_abi.h.
using Surface=struct Surface_T*;
using Chain=struct Chain_T*;
using U=uint32_t;
struct WinInfo {U type;const void* next;U flags;HINSTANCE module;HWND hwnd;};
struct Caps {
 U minimum,maximum;
 VkExtent2D current,minExtent,maxExtent;
 U layers,transforms,transform,alpha,usage;
};
struct Format {U format,space;};
struct ChainInfo {
 U type;const void* next;U flags;Surface surface;
 U count,format,space;VkExtent2D extent;
 U layers,usage,sharing,families;const U* indices;
 U transform,alpha,mode,clipped;Chain old;
};
struct PresentInfo {
 U type;const void* next;U waits;const VkSemaphore* ready;
 U count;const Chain* chains;const U* indices;VkResult* results;
};
struct SemaphoreInfo {U type;const void* next;U flags;};
using Alloc=const VkAllocationCallbacks*;
static_assert(sizeof(ChainInfo)==104&&sizeof(PresentInfo)==64&&sizeof(Caps)==52);
inline int wsiTest(const char* path,const uint64_t* luid=nullptr){
 const bool triangle=luid!=nullptr;
 TestWindow window;
 HMODULE module=triangle?LoadLibraryExW(L"vulkan-1.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32):LoadLibraryA(path);
 Failure failure{"done",0};
 U presents=0;
 try{
  if(!module)throw Failure{"LoadLibrary",int(GetLastError())};
  if(!window.hwnd)throw Failure{"CreateWindow",-3};
  if(triangle){
   RECT client{0,0,641,479};
   AdjustWindowRect(&client,WS_OVERLAPPEDWINDOW,FALSE);
   if(!SetWindowPos(window.hwnd,nullptr,0,0,client.right-client.left,client.bottom-client.top,
                    SWP_NOMOVE|SWP_NOZORDER))throw Failure{"SetWindowPos",int(GetLastError())};
  }
  Probe p;
  if(!triangle)p.get=runtime_probe::entry<Gipa>(module,"vk_icdGetInstanceProcAddr");
  if(!p.get)p.get=runtime_probe::entry<Gipa>(module,"vkGetInstanceProcAddr");
  if(!p.get)throw Failure{"vkGetInstanceProcAddr",-7};
  p.init(true,luid);
  if(triangle){
   printf("GPU %u %s LUID=%016" PRIx64 " nodeMask=1\n",p.gpuIndex,p.props.deviceName,*luid);
   fflush(stdout);
  }
  auto gdpa=p.deviceProc;
  p.deviceProc=nullptr;
#define WSI(name,...) p.fn<VkResult(*)(__VA_ARGS__)>("vk" #name)
  WinInfo win{1000009000,nullptr,0,GetModuleHandleW(nullptr),window.hwnd};
  Surface surface{};
  auto destroySurface=p.fn<void(*)(VkInstance,Surface,Alloc)>("vkDestroySurfaceKHR");
  p.check(WSI(CreateWin32SurfaceKHR,VkInstance,const WinInfo*,Alloc,Surface*)(p.instance,&win,nullptr,&surface));
  p.cleanup.emplace_back([&p,surface,destroySurface]{destroySurface(p.instance,surface,nullptr);});
  U supported=0;
  p.check(WSI(GetPhysicalDeviceSurfaceSupportKHR,VkPhysicalDevice,U,Surface,U*)(p.gpu,p.family,surface,&supported));
  if(!supported)throw Failure{"queue-present",-8};
  Caps caps{};
  p.check(WSI(GetPhysicalDeviceSurfaceCapabilitiesKHR,VkPhysicalDevice,Surface,Caps*)(p.gpu,surface,&caps));
  const U usage=triangle?0x10u:2u;
  if(!(caps.usage&usage)||!caps.alpha)throw Failure{"surface-usage",-11};
  auto formats=WSI(GetPhysicalDeviceSurfaceFormatsKHR,VkPhysicalDevice,Surface,U*,Format*);
  U count=0;
  p.check(formats(p.gpu,surface,&count,nullptr));
  if(!count)throw Failure{"surface-format",-11};
  std::vector<Format> available(count);
  p.check(formats(p.gpu,surface,&count,available.data()));
  Format fmt=available.front();
  for(auto f:available)if(f.format==44)fmt=f;
  auto extent=caps.current;
  if(extent.width==UINT32_MAX){
   auto limit=[](U n,U lo,U hi){return n<lo?lo:n>hi?hi:n;};
   extent={limit(320,caps.minExtent.width,caps.maxExtent.width),
           limit(240,caps.minExtent.height,caps.maxExtent.height)};
  }
  if(!extent.width||!extent.height)throw Failure{"extent",-3};
  U images=caps.minimum;
  if(images<2&&caps.maximum!=1)images=2;
  ChainInfo ci{1000001000,nullptr,0,surface,images,fmt.format?fmt.format:44u,fmt.space,
               extent,1,usage,0,0,nullptr,caps.transform,caps.alpha&(~caps.alpha+1u),2,1,nullptr};
  p.deviceProc=gdpa;
  Chain chain{};
  auto destroyChain=p.fn<void(*)(VkDevice,Chain,Alloc)>("vkDestroySwapchainKHR");
  p.check(WSI(CreateSwapchainKHR,VkDevice,const ChainInfo*,Alloc,Chain*)(p.device,&ci,nullptr,&chain));
  p.cleanup.emplace_back([&p,chain,destroyChain]{destroyChain(p.device,chain,nullptr);});
  auto getImages=WSI(GetSwapchainImagesKHR,VkDevice,Chain,U*,VkImage*);
  p.check(getImages(p.device,chain,&count,nullptr));
  std::vector<VkImage> buffers(count);
  p.check(getImages(p.device,chain,&count,buffers.data()));
  constexpr U presentLayout=1000001002;
  VkRenderPass pass{};
  VkPipeline pipeline{};
  std::vector<VkFramebuffer> targets;
  if(triangle){
   if(!GetModuleHandleW(L"vkbase_d3d11.dll"))throw Failure{"Mesa-DXGI-UMD",-3};
   pass=p.createPass(ci.format,presentLayout);
   pipeline=p.drawPipeline(pass,&extent);
   for(auto image:buffers)targets.push_back(p.framebuffer(pass,image,ci.format,extent));
  }
  auto destroySem=p.fn<void(*)(VkDevice,VkSemaphore,Alloc)>("vkDestroySemaphore");
  auto semaphore=[&]{
   SemaphoreInfo info{9,nullptr,0};
   VkSemaphore sem{};
   p.check(WSI(CreateSemaphore,VkDevice,const SemaphoreInfo*,Alloc,VkSemaphore*)(p.device,&info,nullptr,&sem));
   p.cleanup.emplace_back([&p,sem,destroySem]{destroySem(p.device,sem,nullptr);});
   return sem;
  };
  auto acquired=semaphore();
  // A present wait belongs to its swapchain image until that image is reacquired.
  std::vector<VkSemaphore> readyByImage(count);
  for(auto& signal:readyByImage)signal=semaphore();
  auto idle=p.fn<PFN_vkQueueWaitIdle>("vkQueueWaitIdle");
  auto present=WSI(QueuePresentKHR,VkQueue,const PresentInfo*);
  const U frames=triangle?120u:3u;
  for(;presents<frames;++presents){
   TestWindow::pump();
   U index=0;
   auto result=WSI(AcquireNextImageKHR,VkDevice,Chain,uint64_t,VkSemaphore,VkFence,U*)(
      p.device,chain,5000000000ull,acquired,nullptr,&index);
   if(result!=1000001003)p.check(result);
   if(index>=count)throw Failure{"image-index",-3};
   auto ready=readyByImage[index];
   auto cmd=p.begin();
   const U waitStage=triangle?0x400u:0x1000u;
   if(triangle){
    p.draw(cmd,pass,targets[index],pipeline,extent);
   }else{
    auto barrier=p.fn<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier");
    constexpr U transfer=0x1000,write=0x1000,dst=7;
    VkImageMemoryBarrier b{45,nullptr,0,write,0,dst,UINT32_MAX,UINT32_MAX,buffers[index],{1,0,1,0,1}};
    barrier(cmd,transfer,transfer,0,0,nullptr,0,nullptr,1,&b);
    VkClearColorValue color{};
    color.float32[presents]=color.float32[3]=1;
    p.fn<void(*)(VkCommandBuffer,VkImage,U,const VkClearColorValue*,U,const VkImageSubresourceRange*)>(
       "vkCmdClearColorImage")(cmd,b.image,dst,&color,1,&b.subresourceRange);
    b.srcAccessMask=write;b.dstAccessMask=0;b.oldLayout=dst;b.newLayout=presentLayout;
    barrier(cmd,transfer,0x2000,0,0,nullptr,0,nullptr,1,&b);
   }
   p.check(p.fn<PFN_vkEndCommandBuffer>("vkEndCommandBuffer")(cmd));
   VkSubmitInfo submit{4,nullptr,1,&acquired,&waitStage,1,&cmd,1,&ready};
   p.check(p.fn<PFN_vkQueueSubmit>("vkQueueSubmit")(p.queue,1,&submit,nullptr));
   PresentInfo pi{1000001001,nullptr,1,&ready,1,&chain,&index,nullptr};
   result=present(p.queue,&pi);
   auto waited=idle(p.queue);
   if(result&&result!=1000001003)throw Failure{"vkQueuePresentKHR",result};
   if(waited)throw Failure{"vkQueueWaitIdle",waited};
   if(triangle)Sleep(50);
  }
#undef WSI
 }catch(const Failure& f){failure=f;}
 if(module)FreeLibrary(module);
 printf("{\"step\":\"%s\",\"result\":%d,\"presents\":%u}\n",failure.step,failure.result,presents);
 return !failure.result&&presents==(triangle?120u:3u)?0:1;
}
}
