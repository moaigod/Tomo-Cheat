#pragma once
#include "types.h"
namespace sd {
    bool Ready();
    bool WriteWhole(const char *path, const void *data, size_t size);
    bool Append(const char *path, const void *data, size_t size);
    long ReadWhole(const char *path, void *buf, size_t max);
}
