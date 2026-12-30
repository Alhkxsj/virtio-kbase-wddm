#pragma once

// Both DDIs emit one zero DWORD. Leave the cursor untouched on failure.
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
