#include <cstdlib>
#include <cstdint>
#include <cstring>
using u32=uint32_t;
using PUCHAR=unsigned char*;
using NTSTATUS=int;
constexpr int STATUS_SUCCESS=0,STATUS_INVALID_PARAMETER=-1,STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER=-2;
static void RtlZeroMemory(void* dst,size_t len){std::memset(dst,0,len);}
#include "../kmd/dma_marker.h"

struct Request {void* pDmaBuffer;u32 DmaSize;};
int main(){
 struct Present {struct {bool Flip,Blt;} Flags;void* pDmaBuffer;};
 Present flip{{true,false},nullptr};
 if(!IsMmioFlip(&flip))std::abort();
 flip.pDmaBuffer=&flip;
 if(IsMmioFlip(&flip))std::abort();
 Present blt{{false,true},nullptr};
 if(IsMmioFlip(&blt))std::abort();
 if(EmitDmaMarker<Request>(nullptr)!=STATUS_INVALID_PARAMETER)std::abort();
 Request empty{nullptr,4};
 if(EmitDmaMarker(&empty)!=STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER)std::abort();
 for(u32 size=0;size<=8;size++){
  unsigned char buffer[10];
  std::memset(buffer,0xab,sizeof buffer);
  Request req{buffer+1,size};
  const auto status=EmitDmaMarker(&req);
  const bool fits=size>=4;
  if(status!=(fits?STATUS_SUCCESS:STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER))std::abort();
  if(req.pDmaBuffer!=buffer+(fits?5:1)||req.DmaSize!=size)std::abort();
  for(u32 i=0;i<sizeof buffer;i++){
   if(buffer[i]!=(fits&&i>=1&&i<5?0:0xab))std::abort();
  }
 }
}
