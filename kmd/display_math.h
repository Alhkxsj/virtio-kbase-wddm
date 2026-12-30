#pragma once
#include "../include/kbase_wire.h"
namespace wire {
constexpr u32 cursorEdge=64,cursorBytes=cursorEdge*cursorEdge*4;
constexpr u32 refreshHz=60,blankLines=30;
inline u32 VirtualLine(u64 ticks,u32 height){
 // Reduce 100 ns interrupt time before multiplying, even after long uptimes.
 constexpr u64 second=10000000;
 return u32(((ticks%second)*refreshHz%second)*(height+blankLines)/second);
}
// First 100 ns tick in the next blanking interval, on the VirtualLine clock.
inline u64 UntilBlank(u64 ticks,u32 height){
 constexpr u64 second=10000000;
 const u64 lines=u64(height)+blankLines;
 const u64 start=(second*height+lines-1)/lines;
 const u64 phase=ticks%second*refreshHz%second;
 const u64 delta=(phase<start?start:second+start)-phase;
 return (delta+refreshHz-1)/refreshHz;
}
inline bool CursorLayout(u32 w,u32 h,u32 pitch,u32 x,u32 y){
 return w&&h&&w<=cursorEdge&&h<=cursorEdge&&pitch>=w*4&&pitch<=4096&&x<w&&y<h;
}
inline u32 CursorCoord(int pos,u32 hot){
 return pos < -int(hot)?0u:u32(pos)+hot;
}
struct CursorCreate { Header h; u32 id,format,width,height; };
struct CursorAttach { Header h; u32 id,count; u64 address; u32 length,pad; };
struct CursorUpload { Header h; Rect rect; u64 offset; u32 id,pad; };
static_assert(sizeof(CursorCreate)==40&&sizeof(CursorAttach)==48&&sizeof(CursorUpload)==56);
}
