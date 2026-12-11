#pragma once
// Tiny SD card helper. Eden maps the emulated SD card to <Eden data folder>/sdmc on the PC,
// so files written here can be opened (and copied from) on the computer.
#include "types.h"

namespace sd {
    constexpr const char *kDir = "sd:/LTDTroubleMenu";

    bool Ready();                                   // mounts on first call
    bool WriteWhole(const char *path, const void *data, size_t size);
    bool Append(const char *path, const void *data, size_t size);
    long ReadWhole(const char *path, void *buf, size_t max);   // bytes read or -1
}
