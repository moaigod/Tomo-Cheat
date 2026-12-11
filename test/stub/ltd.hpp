#pragma once
#include "types.h"
namespace ltd {
    constexpr int kMaxMii = 70;
    void *GetMiiMgr();
    bool IsReadable(const void *p, size_t size);
    bool IsScannableType(u32 memType);
}
