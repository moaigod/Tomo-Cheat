#pragma once
#include "types.h"
typedef struct { u64 addr, size; u32 type, attr, perm, device_refcount, ipc_refcount, padding; } MemoryInfo;
enum { Perm_R = 1, Perm_W = 2, Perm_X = 4, Perm_Rw = 3 };
Result svcQueryMemory(MemoryInfo *mi, u32 *pi, u64 addr);
