#pragma once
#include <ntddk.h>
extern "C" {
#include <dispmprt.h>
}
#include <intrin.h>
#pragma intrinsic(_InterlockedExchange, _InterlockedCompareExchange, _InterlockedIncrement)
#include "../include/vkb_abi.h"
#include "display_math.h"
#include "flip_mailbox.h"
#include "fence_queue.h"
using namespace wire;
struct Region { PHYSICAL_ADDRESS pa; ULONG size; PUCHAR va; };
struct Queue {
 PUCHAR data; USHORT n,avail,used; ULONG notify;
 volatile LONG active; KEVENT done; ULONG length;
};
constexpr u32 kDeviceMagic=0x3244564b, kOpenAllocMagic=0x324f564b;
constexpr u64 kArenaBase=4ULL<<20;
struct Adapter;
struct VkbProcess { HANDLE pid; };
struct VkbDevice {
 HANDLE token;
 u32 magic; Adapter* a; HANDLE ownerPid;
 u32 ctxId,shmemSlot,shmemResId;
 u64 shmemOff,arenaGpuVa;
 PUCHAR shmemVa;
 u32 seq;
 bool ctxReady,closing;
 LIST_ENTRY link,opens,registry;
 volatile LONG refCount;
};
struct VkbAlloc {
 HANDLE token;
 u32 magic;
 bool primary;
 u32 width,height,stride,format,fourcc,vidPnSourceId;
 u64 size;
 u32 hostBoId,resId;
 u64 gpuVa;
 D3DDDIFORMAT d3dFmt;
 u32 kind,boFlags,ownerCtx,dxgiFormat;
 VkbDevice* ownerDev;
 u64 arenaOff;
 LIST_ENTRY link;
};
struct VkbOpenAlloc {
 HANDLE token;
 u32 magic; VkbAlloc* alloc; VkbDevice* dev; u64 gpuVa; bool attached,queryOnly;
 LIST_ENTRY link;
};
struct Adapter {
 DXGKRNL_INTERFACE dx;
 PDEVICE_OBJECT pdo;
 Region bars[3];
 PUCHAR common,notify,config;
 ULONG stride,notifySize;
 Queue q[2];
 KMUTEX lock,powerLock;
 EX_RUNDOWN_REF users;
 LIST_ENTRY devices,allocations;
 u32 shmemSlotMask[2];
 volatile LONG nextCtxId;
 volatile LONG online,pending,fault,controlRekicks,controlRecoveries;
 bool context,blob,visible,resetPending;
 u32 seq,dispW,dispH;
 bool cursorEnabled,cursorVisible,cursorReady;
 u32 cursorId,hotX,hotY;
 int cursorX,cursorY;
 u64 arenaGpuVa;
 volatile LONG nextResId,lastSubmittedFence,lastCompletedFence,lastBindFail;
 u64 issued,prefix;
 Packet info;
 SubmitBuffer submit;
 VkbAlloc* activePrimary;
 // Sample under DeviceLock on diagnostic requests, never write the registry from DIRQL.
 volatile LONG addressCalls,vsyncCalls,nonzeroAddresses;
 volatile LONG presents,blts,flipsRequested,presentErrors;
 ULONG rejectedImages,rejectedFormat,primaryQueries,surfaceErrors,lastSurfaceError;
 volatile LONG commits,commitPrimaries,showCalls,hideCalls;
 ULONG standardPrimaries,clientPrimaries;
 ULONG selections,freedPrimary,stops,failedFlips;
 FlipMailbox flips;
 volatile LONG64 displayAddress;
 volatile LONG addressedVsync;
 volatile LONG flipPending,workerStop,vsyncEnabled;
 KEVENT flipEvent,workerExited;
 PVOID workerObj;
 KSPIN_LOCK fenceLock;
 KDPC fenceDpc;
 FenceQueue fences;
 KEVENT fenceIdle;
};
// DeviceLock protects the pointer. TDR diagnostics read only the cached ID.
inline void SetActivePrimary(Adapter* a,VkbAlloc* al,LONGLONG address=0){
 InterlockedExchange64(&a->displayAddress,al?address:0);
 if(al)++a->selections;
 a->activePrimary=al;
 WriteUInt32NoFence(&a->info.activePrimaryResId,al?al->resId:0);
}
inline USHORT Read16(PUCHAR p){return READ_REGISTER_USHORT((PUSHORT)p);}
inline void Write16(PUCHAR p,USHORT n){WRITE_REGISTER_USHORT((PUSHORT)p,n);}
inline void Write32(PUCHAR p,ULONG n){WRITE_REGISTER_ULONG((PULONG)p,n);}
NTSTATUS Pci(Adapter*);
NTSTATUS Init(Adapter*);
bool Shutdown(Adapter*);
bool Reset(Adapter*);
bool Transfer(Adapter*,void*,ULONG,u32);
bool TransferCursor(Adapter*,void*,ULONG);
bool Open(Adapter*);
void Close(Adapter*);
bool Nop(Adapter*);
bool Probe(Adapter*);
void Drain(Adapter*,Queue&);
bool VkbRetirePrefix(Adapter* a,u64 n);
bool CreateDmaHeapScanout(Adapter*,VkbAlloc*);
bool DestroyDmaHeapScanout(Adapter*,VkbAlloc*);
bool EnsureScanout(Adapter*,VkbAlloc*);
bool ApplyScanout(Adapter*,const VkbAlloc*,bool visible);
bool FlushScanout(Adapter*,u32 resId,u32 x,u32 y,u32 w,u32 h);
bool SetScanoutVisibility(Adapter*,bool visible);
bool RunScanoutTest(Adapter*,u32 count,u32* completed,u64* lastVa,u32* lastRes);
bool SyncCursorVisibility(Adapter*,bool);
void InstallCursor(DRIVER_INITIALIZATION_DATA&);
bool RunCursorTest(Adapter*,u32 count,u32* completed);
NTSTATUS StartWorker(Adapter*);
void StopWorker(Adapter*);
bool SignalFlip(Adapter*,HANDLE,LONGLONG);
void WakeDisplayWorker(Adapter*);
void InstallVidpn(DRIVER_INITIALIZATION_DATA&);
void InstallAdapter(DRIVER_INITIALIZATION_DATA&);
void InstallAlloc(DRIVER_INITIALIZATION_DATA&);
void InstallIrq(DRIVER_INITIALIZATION_DATA&);
void InstallEscape(DRIVER_INITIALIZATION_DATA&);
void InitDebugTrace();
void TraceReg(PCWSTR name, ULONG value);

struct DeviceLock {
 Adapter* a;
 explicit DeviceLock(Adapter* adapter):a(adapter){KeWaitForSingleObject(&a->lock,Executive,KernelMode,FALSE,nullptr);}
 ~DeviceLock(){KeReleaseMutex(&a->lock,FALSE);}
};
inline u64 ArenaBytes(Adapter*a){
 return a->bars[2].size>kArenaBase+kShmemBytes?a->bars[2].size-kArenaBase-kShmemBytes:0;
}
// Resolve opaque allocation tokens only under DeviceLock.
VkbAlloc* Allocation(Adapter*,HANDLE);
struct DevicePin {
 Adapter* a;
 explicit DevicePin(HANDLE);
 ~DevicePin(){if(a)ExReleaseRundownProtection(&a->users);}
 VkbDevice* resolve(HANDLE);
};
HANDLE NewToken();
struct AdapterPin {
 Adapter* a;
 explicit AdapterPin(Adapter* p):a(ExAcquireRundownProtection(&p->users)?p:nullptr){}
 ~AdapterPin(){if(a)ExReleaseRundownProtection(&a->users);}
};
void FreeAll(Adapter*);
VkbDevice* FindDevice(Adapter*,HANDLE,u32);
void DropDevice(VkbDevice*);
void ReleaseHost(VkbDevice*);
bool InitHost(VkbDevice*,VkbCtxInitPkt*);
bool Send(VkbDevice*,const void*,u32,void*,u32,u32=0);
bool ResourceVa(VkbDevice*,u32,u64*,u64*,u64*);
NTSTATUS Residency(Adapter*,DXGKARG_BUILDPAGINGBUFFER*);
NTSTATUS QuerySurface(VkbDevice*,VkbSurfacePkt*);
NTSTATUS QueryBo(VkbDevice*,VkbBoQueryPkt*);
void CloseOpens(VkbDevice*);
