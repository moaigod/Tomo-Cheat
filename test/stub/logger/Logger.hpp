#pragma once
// In-memory log shown inside the mod menu, mirrored to sd:/LTDTroubleMenu/log.txt.
#include <stdarg.h>
#include "types.h"

class Logger {
public:
    static void log(const char *fmt, ...);
    static void log(const char *fmt, va_list args);
    static const char *buffer();   // whole in-menu log, newest last (only safe on one thread)
    static size_t copy(char *out, size_t outSize);   // thread-safe snapshot, NUL-terminated
    static void clear();
    static void flushToSd();       // call periodically from the render thread
    static bool sdOk();
};
