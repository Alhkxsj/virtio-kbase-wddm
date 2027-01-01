#include <windows.h>
#include <d3dkmthk.h>
#include <cstdio>
#include <cinttypes>
#include <cstring>
#include <cstdlib>
#include "../../include/vkb_abi.h"
#include "phase2.h"
#include "panvk_test.h"
static bool ParseCount(const char* s,uint32_t maxVal,uint32_t* out){
 char* end=nullptr;
 unsigned long v=strtoul(s,&end,10);
 if(!s[0]||*end||!v||v>maxVal)return false;
 *out=(uint32_t)v;
 return true;
}
#include "d3d_probe.h"
#include "window_test.h"
#include "d3d11_stress.h"
#include "d2d_soak.h"
#include "wsi_test.h"
static int CheckVulkanLoader(){
 HMODULE loader=LoadLibraryExW(L"vulkan-1.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
 if(!loader){
  printf("Cannot load System32\\vulkan-1.dll from ARM64 (Win32 %lu)\n",GetLastError());
  return 9;
 }
 auto get=runtime_probe::entry<panvk::Gipa>(loader,"vkGetInstanceProcAddr");
 auto enumerate=runtime_probe::entry<panvk::PFN_vkEnumerateInstanceVersion>(loader,"vkEnumerateInstanceVersion");
 uint32_t version=0;
 const bool ok=get&&enumerate&&enumerate(&version)==0&&version>=panvk::api14;
 printf("System32 Vulkan loader %u.%u.%u, ARM64 Step 1 %s\n",
        version>>22,(version>>12)&1023u,version&4095u,ok?"ready":"requires Vulkan 1.4");
 FreeLibrary(loader);
 return ok?0:9;
}
static int ClockProbe(D3DKMT_HANDLE adapter){
 D3DKMT_QUERYCLOCKCALIBRATION c1{};
 c1.hAdapter=adapter;
 c1.NodeOrdinal=0;
 c1.PhysicalAdapterIndex=0;
 const NTSTATUS s1=D3DKMTQueryClockCalibration(&c1);
 Sleep(10);
 D3DKMT_QUERYCLOCKCALIBRATION c2{};
 c2.hAdapter=adapter;
 c2.NodeOrdinal=0;
 c2.PhysicalAdapterIndex=0;
 const NTSTATUS s2=D3DKMTQueryClockCalibration(&c2);
 const bool ok=s1>=0&&s2>=0&&
  c1.ClockData.GpuFrequency>0&&c2.ClockData.GpuFrequency>0&&
  c1.ClockData.GpuClockCounter>0&&c1.ClockData.CpuClockCounter>0&&
  c2.ClockData.GpuClockCounter>c1.ClockData.GpuClockCounter&&
  c2.ClockData.CpuClockCounter>c1.ClockData.CpuClockCounter;
 printf("{\"clockProbe\":%s,\"status1\":\"0x%08lx\",\"status2\":\"0x%08lx\","
        "\"gpuFrequency\":%" PRIu64 ",\"gpuClock1\":%" PRIu64 ",\"gpuClock2\":%" PRIu64 ","
        "\"cpuClock1\":%" PRIu64 ",\"cpuClock2\":%" PRIu64 "}\n",
        ok?"true":"false",ULONG(s1),ULONG(s2),
        uint64_t(c1.ClockData.GpuFrequency),
        uint64_t(c1.ClockData.GpuClockCounter),uint64_t(c2.ClockData.GpuClockCounter),
        uint64_t(c1.ClockData.CpuClockCounter),uint64_t(c2.ClockData.CpuClockCounter));
 return ok?0:6;
}
int main(int argc,char** argv){
 if(argc==2&&!strcmp(argv[1],"--check-loader"))return CheckVulkanLoader();
 if(argc==2&&!strcmp(argv[1],"--d3d11-window-test"))return runtime_probe::windowTest();
 if(argc==2&&!strcmp(argv[1],"--d3d11-stress-test"))return runtime_probe::stressTest();
 if(argc==2&&!strcmp(argv[1],"--d2d-test"))return runtime_probe::d2dTest();
 if(argc==2&&!strcmp(argv[1],"--soak-test"))return runtime_probe::soakTest();
 if(argc==3&&!strcmp(argv[1],"--vk-wsi-test"))return panvk::wsiTest(argv[2]);
 if(argc==2&&!strcmp(argv[1],"--d3d11-probe"))return runtime_probe::run();
 if(argc==3&&!strcmp(argv[1],"--panvk-test"))return panvk::run(argv[2]);
 if(argc==2&&!strcmp(argv[1],"--self-test")){
  if(!Golden())return 1;
  puts("{\"abi\":1,\"passed\":true}");return 0;
 }
 Packet p{};p.h.size=sizeof p;p.h.major=1;
 bool child=(argc==4||(argc==5&&!strcmp(argv[4],"surface")))&&!strcmp(argv[1],"--phase2-child");
 bool triangle=argc==2&&!strcmp(argv[1],"--vk-triangle");
 bool clockProbe=argc==2&&!strcmp(argv[1],"--clock-probe");
 bool image=argc==2&&!strcmp(argv[1],"--surface-test");
 bool phaseTest=image||(argc==2&&!strcmp(argv[1],"--phase2-test"));
 if(child||triangle||clockProbe||phaseTest||(argc==2&&!strcmp(argv[1],"--info")))p.h.op=VKB_ESC_QUERY_INFO;
 else if(argc==2&&!strcmp(argv[1],"--arena-probe"))p.h.op=VKB_ESC_PROBE_ARENA;
 else if(argc==3&&!strcmp(argv[1],"--nop-bench")){
  if(!ParseCount(argv[2],100000,&p.count))return 2;
  p.h.op=VKB_ESC_RUN_NOP_BENCH;
 }else if((argc==2||argc==3)&&!strcmp(argv[1],"--scanout-test")){
  p.count=100;
  if(argc==3&&!ParseCount(argv[2],500,&p.count))return 2;
  p.h.op=VKB_ESC_SCANOUT_TEST;
 }else if((argc==2||argc==3)&&!strcmp(argv[1],"--cursor-test")){
  p.count=1000;
  if(argc==3&&!ParseCount(argv[2],50000,&p.count))return 2;
  p.h.op=VKB_ESC_CURSOR_TEST;
 }else return 2;
 if(p.h.op!=VKB_ESC_QUERY_INFO){
  HANDLE token;TOKEN_PRIVILEGES t{};t.PrivilegeCount=1;t.Privileges[0].Attributes=SE_PRIVILEGE_ENABLED;
  if(!OpenProcessToken(GetCurrentProcess(),TOKEN_ADJUST_PRIVILEGES,&token))return 3;
  const bool enabled=LookupPrivilegeValueW(nullptr,L"SeDebugPrivilege",&t.Privileges[0].Luid)&&
   AdjustTokenPrivileges(token,FALSE,&t,0,nullptr,nullptr)&&GetLastError()==ERROR_SUCCESS;
  CloseHandle(token);
  if(!enabled)return 3;
 }
 D3DKMT_ENUMADAPTERS list{};
 const NTSTATUS enumeration=D3DKMTEnumAdapters(&list);
 if(enumeration<0){
  fprintf(stderr,"D3DKMTEnumAdapters failed 0x%08lx\n",ULONG(enumeration));
  return 4;
 }
 const Packet request=p;
 bool matched=false;
 int rc=5;
 for(UINT i=0;i<list.NumAdapters;i++){
  auto a=list.Adapters[i];D3DKMT_QUERYADAPTERINFO q{};
  D3DKMT_ADAPTERADDRESS addr{};
  q.hAdapter=a.hAdapter;q.Type=KMTQAITYPE_ADAPTERADDRESS;q.pPrivateDriverData=&addr;q.PrivateDriverDataSize=sizeof addr;
  D3DKMT_ESCAPE e{};e.hAdapter=a.hAdapter;e.Type=D3DKMT_ESCAPE_DRIVERPRIVATE;
  e.pPrivateDriverData=&p;e.PrivateDriverDataSize=sizeof p;
  if(!matched){
   p=request;
   const NTSTATUS query=D3DKMTQueryAdapterInfo(&q);
   const NTSTATUS status=query<0?query:D3DKMTEscape(&e);
   matched=status>=0&&p.capset==6;
   if(!matched&&argc==2&&!strcmp(argv[1],"--info"))
    fprintf(stderr,"adapter %08lx%08lx sources=%u %s status=0x%08lx capset=%u\n",
     ULONG(a.AdapterLuid.HighPart),a.AdapterLuid.LowPart,a.NumOfSources,
     query<0?"QueryAdapterInfo":"Escape",ULONG(status),status<0?0u:p.capset);
   if(matched){
    if(child)rc=phase2::Child(a.hAdapter,argv[2],argv[3],argc==5);
    else if(triangle){
     uint64_t luid=0;
     memcpy(&luid,&a.AdapterLuid,sizeof luid);
     rc=panvk::wsiTest(nullptr,&luid);
    }
    else if(clockProbe)rc=ClockProbe(a.hAdapter);
    else if(phaseTest)rc=phase2::Run(a.hAdapter,image);else{
    printf("{\"luid\":\"%08lx%08lx\",\"subsys\":\"%04x:%04x\",\"display\":[%u,%u],\"bar\":[%" PRIu64 ",%" PRIu64 ",%" PRIu64 "],\"queues\":[%u,%u],\"gpu_id\":%u,\"caps\":%u,\"capset\":%u,\"props_bytes\":%u,\"completed\":%u,\"scanout_res\":%u,\"active_primary\":%u,\"scanout_va\":\"0x%" PRIx64 "\"}\n",
     ULONG(a.AdapterLuid.HighPart),a.AdapterLuid.LowPart,
     p.subVendor,p.subSystem,p.width,p.height,
     p.bar[0],p.bar[1],p.bar[2],p.queues[0],p.queues[1],
     p.gpu,p.caps,p.capset,p.props,p.completed,
     p.scanoutResId,p.activePrimaryResId,p.scanoutVa);
    rc=0;}
   }
  }
  D3DKMT_CLOSEADAPTER close{a.hAdapter};
  const NTSTATUS closeSt=D3DKMTCloseAdapter(&close);(void)closeSt;
 }
 if(!matched)puts("{\"error\":\"no matching adapter or diagnostic failed\"}");
 return rc;
}
