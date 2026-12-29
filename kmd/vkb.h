#pragma once
#include <ntddk.h>
extern "C" {
#include <dispmprt.h>
}
#include <intrin.h>
#pragma intrinsic(_InterlockedExchange, _InterlockedCompareExchange, _InterlockedIncrement)
#include "../include/vkb_abi.h"
using namespace wire;
struct Region { PHYSICAL_ADDRESS pa; ULONG size; PUCHAR va; };
struct Queue {
 PUCHAR data; USHORT n,avail,used; ULONG notify;
 volatile LONG active; KEVENT done; ULONG length;
};
struct VkbAllocPriv {
 u32 magic;
 u32 primary;
 u32 width,height,stride,format,fourcc,vidPnSourceId;
};
constexpr u32 kAllocMagic=0x31424B56u;
struct VkbAlloc {
 u32 magic;
 bool primary;
 u32 width,height,stride,format,fourcc,vidPnSourceId;
 u64 size;
 u32 hostBoId,resId;
 u64 gpuVa;
 D3DDDIFORMAT d3dFmt;
};
struct VkbFlipInfo {
 u32 resId,width,height,stride,format;
};
struct Adapter {
 DXGKRNL_INTERFACE dx;
 PDEVICE_OBJECT pdo;
 Region bars[3];
 PUCHAR common,notify,config;
 ULONG stride,notifySize;
 Queue q[2];
 KMUTEX lock;
 volatile LONG online,pending,fault;
 bool context,blob,visible;
 u32 seq,dispW,dispH;
 u64 arenaGpuVa;
 volatile LONG nextResId,wddmFence;
 u64 issued,prefix;
 Packet info;
 VkbAlloc* activePrimary;
 VkbFlipInfo pendingFlip;
 volatile LONG flipPending,flipSeq,workerStop,vsyncEnabled;
 KEVENT flipEvent;
 PVOID workerObj;
};
inline USHORT Read16(PUCHAR p){return READ_REGISTER_USHORT((PUSHORT)p);}
inline void Write16(PUCHAR p,USHORT n){WRITE_REGISTER_USHORT((PUSHORT)p,n);}
inline void Write32(PUCHAR p,ULONG n){WRITE_REGISTER_ULONG((PULONG)p,n);}
NTSTATUS Pci(Adapter*);
NTSTATUS Init(Adapter*);
void Shutdown(Adapter*);
bool Reset(Adapter*);
bool Transfer(Adapter*,void*,ULONG,u32);
bool TransferCursor(Adapter*,void*,ULONG);
bool Open(Adapter*);
void Close(Adapter*);
bool Nop(Adapter*);
bool Probe(Adapter*);
void Drain(Adapter*,Queue&);
bool VkbRetirePrefix(Adapter*,u64);
bool CreateDmaHeapScanout(Adapter*,VkbAlloc*);
void DestroyDmaHeapScanout(Adapter*,VkbAlloc*);
bool ApplyScanout(Adapter*,VkbAlloc*,bool visible);
bool FlushScanout(Adapter*,u32 resId,u32 x,u32 y,u32 w,u32 h);
bool RunScanoutTest(Adapter*,u32 count,u32* completed,u64* lastVa,u32* lastRes);
bool RunCursorTest(Adapter*,u32 count,u32* completed);
NTSTATUS StartWorker(Adapter*);
void StopWorker(Adapter*);
void SignalFlip(Adapter*,const VkbFlipInfo&);
void NotifyVsync(Adapter*);
void InstallVidpn(DRIVER_INITIALIZATION_DATA&);
void InstallAdapter(DRIVER_INITIALIZATION_DATA&);
void InstallAlloc(DRIVER_INITIALIZATION_DATA&);
void InstallIrq(DRIVER_INITIALIZATION_DATA&);
void InstallEscape(DRIVER_INITIALIZATION_DATA&);
void InitDebugTrace();
void TraceReg(PCWSTR name, ULONG value);
