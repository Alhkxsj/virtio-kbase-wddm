#pragma once
#include <ntddk.h>
extern "C" {
#include <dispmprt.h>
}
#include <intrin.h>
#pragma intrinsic(_InterlockedExchange, _InterlockedCompareExchange)
#include "../include/vkb_abi.h"
using namespace wire;
struct Region {PHYSICAL_ADDRESS pa; ULONG size; PUCHAR va;};
struct Queue {
 PUCHAR data; USHORT n,avail,used; ULONG notify;
 volatile LONG active; KEVENT done; ULONG length;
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
 u32 seq;
 volatile LONG wddmFence;
 u64 issued,prefix;
 Packet info;
};
inline USHORT Read16(PUCHAR p){return READ_REGISTER_USHORT((PUSHORT)p);}
inline void Write16(PUCHAR p,USHORT n){WRITE_REGISTER_USHORT((PUSHORT)p,n);}
inline void Write32(PUCHAR p,ULONG n){WRITE_REGISTER_ULONG((PULONG)p,n);}
NTSTATUS Pci(Adapter*);
NTSTATUS Init(Adapter*);
void Shutdown(Adapter*);
bool Reset(Adapter*);
bool Transfer(Adapter*,void*,ULONG,u32);
bool Open(Adapter*);
void Close(Adapter*);
bool Nop(Adapter*);
bool Probe(Adapter*);
void Drain(Adapter*,Queue&);
bool VkbRetirePrefix(Adapter*,u64);
void InstallVidpn(DRIVER_INITIALIZATION_DATA&);
void InstallAdapter(DRIVER_INITIALIZATION_DATA&);
void InstallIrq(DRIVER_INITIALIZATION_DATA&);
void InstallEscape(DRIVER_INITIALIZATION_DATA&);
void TraceReg(PCWSTR name, ULONG value);
