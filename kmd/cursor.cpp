#include "vkb.h"

// The cursor queue owns the contiguous pages following its ring and command
// buffers. Keep the backing alive until the device reset stops all DMA.
static bool PrepareCursor(Adapter* a,PUCHAR pixels){
 if(a->cursorId)return true;
 const u32 id=static_cast<u32>(InterlockedIncrement(&a->nextResId));
 CursorCreate create{{0x101},id,kFmtB8G8R8A8,cursorEdge,cursorEdge};
 if(!Transfer(a,&create,sizeof create,0x1100))return false;
 CursorAttach attach{{0x106},id,1,static_cast<u64>(MmGetPhysicalAddress(pixels).QuadPart),cursorBytes,0};
 if(!Transfer(a,&attach,sizeof attach,0x1100)){
  Pair unref{{0x102},id,0};
  Transfer(a,&unref,sizeof unref,0x1100);
  return false;
 }
 a->cursorId=id;
 return true;
}
static bool SendCursor(Adapter* a,bool update,bool show,int x,int y,u32 hotX,u32 hotY){
 UpdateCursor cmd{};
 cmd.h.type=update?0x300u:0x301u;
 cmd.pos={0,CursorCoord(x,hotX),CursorCoord(y,hotY),0};
 cmd.res=show?a->cursorId:0;
 cmd.hot_x=hotX;cmd.hot_y=hotY;
 return TransferCursor(a,&cmd,sizeof cmd);
}
bool SyncCursorVisibility(Adapter* a,bool visible){
 return SendCursor(a,true,visible,a->cursorX,a->cursorY,a->hotX,a->hotY);
}
static NTSTATUS Position(HANDLE ctx,const DXGKARG_SETPOINTERPOSITION* p){
 if(!ctx||!p||p->VidPnSourceId!=0)return STATUS_INVALID_PARAMETER;
 auto a=static_cast<Adapter*>(ctx);
 if(!a->cursorEnabled)return STATUS_NOT_SUPPORTED;
 AdapterPin pin(a);if(!pin.a)return STATUS_DELETE_PENDING;
 DeviceLock guard(a);
 if(!a->online||!a->visible)return STATUS_SUCCESS;
 if(a->fault)return STATUS_DEVICE_NOT_READY;
 const bool show=p->Flags.Visible!=0;
 const int x=show?p->X:a->cursorX,y=show?p->Y:a->cursorY;
 if(a->cursorReady&&!SendCursor(a,show!=a->cursorVisible,show,x,y,a->hotX,a->hotY))
  return STATUS_IO_DEVICE_ERROR;
 a->cursorX=x;a->cursorY=y;a->cursorVisible=show;
 return STATUS_SUCCESS;
}
static NTSTATUS Shape(HANDLE ctx,const DXGKARG_SETPOINTERSHAPE* p){
 if(!ctx||!p||p->VidPnSourceId!=0)return STATUS_INVALID_PARAMETER;
 auto a=static_cast<Adapter*>(ctx);
 if(!a->cursorEnabled||!p->Flags.Color||p->Flags.Monochrome||p->Flags.MaskedColor)return STATUS_NOT_SUPPORTED;
 if(!p->pPixels||!CursorLayout(p->Width,p->Height,p->Pitch,p->XHot,p->YHot))return STATUS_INVALID_PARAMETER;
 AdapterPin pin(a);if(!pin.a)return STATUS_DELETE_PENDING;
 DeviceLock guard(a);
 if(!a->online||a->fault||!a->q[1].data)return STATUS_DEVICE_NOT_READY;
 auto pixels=a->q[1].data+20480;
 if(!PrepareCursor(a,pixels))return STATUS_IO_DEVICE_ERROR;
 RtlZeroMemory(pixels,cursorBytes);
 const auto src=static_cast<const UCHAR*>(p->pPixels);
 for(u32 row=0;row<p->Height;row++)
  RtlCopyMemory(pixels+row*cursorEdge*4,src+row*p->Pitch,p->Width*4);
 CursorUpload upload{{0x105},{0,0,cursorEdge,cursorEdge},0,a->cursorId,0};
 a->cursorReady=false;
 if(!Transfer(a,&upload,sizeof upload,0x1100))return STATUS_IO_DEVICE_ERROR;
 if(a->visible&&a->cursorVisible&&!SendCursor(a,true,true,a->cursorX,a->cursorY,p->XHot,p->YHot))
  return STATUS_IO_DEVICE_ERROR;
 a->cursorReady=true;
 a->hotX=p->XHot;a->hotY=p->YHot;
 return STATUS_SUCCESS;
}
void InstallCursor(DRIVER_INITIALIZATION_DATA& d){
 d.DxgkDdiSetPointerPosition=Position;
 d.DxgkDdiSetPointerShape=Shape;
}
