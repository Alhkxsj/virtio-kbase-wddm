#pragma once

// FlipOnVSyncMmIo defers programming to SetVidPnSourceAddress.
template<class Request>
static bool IsMmioFlip(const Request* p){
 return p->Flags.Flip&&!p->Flags.Blt&&!p->pDmaBuffer;
}

// DMA-backed requests emit one zero DWORD.
template<class Request>
static NTSTATUS EmitDmaMarker(Request* request){
 if(!request)return STATUS_INVALID_PARAMETER;
 if(!request->pDmaBuffer||request->DmaSize<sizeof(u32))
  return STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER;
 auto bytes=static_cast<PUCHAR>(request->pDmaBuffer);
 RtlZeroMemory(bytes,sizeof(u32));
 request->pDmaBuffer=bytes+sizeof(u32);
 return STATUS_SUCCESS;
}
