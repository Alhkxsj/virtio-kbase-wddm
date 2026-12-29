#include <windows.h>
#include <d3dkmthk.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include "../../include/vkb_abi.h"
int main(int argc,char** argv){
 if(argc==2&&!strcmp(argv[1],"--self-test")){
  if(!Golden())return 1;
  puts("{\"abi\":1,\"passed\":true}");return 0;
 }
 Packet p{};p.h.size=sizeof p;p.h.major=1;
 if(argc==2&&!strcmp(argv[1],"--info"))p.h.op=1;
 else if(argc==2&&!strcmp(argv[1],"--arena-probe"))p.h.op=3;
 else if(argc==3&&!strcmp(argv[1],"--nop-bench")){
  char* end;p.count=strtoul(argv[2],&end,10);
  if(*end||!p.count||p.count>100000)return 2;
  p.h.op=2;
 }else return 2;
 if(p.h.op!=1){
  HANDLE token;TOKEN_PRIVILEGES t{};t.PrivilegeCount=1;t.Privileges[0].Attributes=SE_PRIVILEGE_ENABLED;
  if(!OpenProcessToken(GetCurrentProcess(),TOKEN_ADJUST_PRIVILEGES,&token))return 3;
  LookupPrivilegeValueW(nullptr,L"SeDebugPrivilege",&t.Privileges[0].Luid);
  AdjustTokenPrivileges(token,FALSE,&t,0,nullptr,nullptr);CloseHandle(token);
 }
 D3DKMT_ENUMADAPTERS list{};
 if(D3DKMTEnumAdapters(&list)<0)return 4;
 int rc=5;
 for(UINT i=0;i<list.NumAdapters;i++){
  auto a=list.Adapters[i];D3DKMT_QUERYADAPTERINFO q{};
  D3DKMT_ADAPTERADDRESS addr{};
  q.hAdapter=a.hAdapter;q.Type=KMTQAITYPE_ADAPTERADDRESS;q.pPrivateDriverData=&addr;q.PrivateDriverDataSize=sizeof addr;
  D3DKMT_ESCAPE e{};e.hAdapter=a.hAdapter;e.Type=D3DKMT_ESCAPE_DRIVERPRIVATE;
  e.pPrivateDriverData=&p;e.PrivateDriverDataSize=sizeof p;
  if(rc&&D3DKMTQueryAdapterInfo(&q)>=0&&D3DKMTEscape(&e)>=0&&p.capset==6){
   printf("{\"luid\":\"%08lx%08lx\",\"bar\":[%llu,%llu,%llu],\"queues\":[%u,%u],\"gpu_id\":%u,\"caps\":%u,\"capset\":%u,\"props_bytes\":%u,\"completed\":%u}\n",a.AdapterLuid.HighPart,a.AdapterLuid.LowPart,p.bar[0],p.bar[1],p.bar[2],p.queues[0],p.queues[1],p.gpu,p.caps,p.capset,p.props,p.completed);
   rc=0;
  }
  D3DKMT_CLOSEADAPTER close{a.hAdapter};D3DKMTCloseAdapter(&close);
 }
 if(rc)puts("{\"error\":\"no matching adapter or diagnostic failed\"}");
 return rc;
}
