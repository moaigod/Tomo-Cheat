// The module is never unloaded, so static destructors never need to run.
extern "C" {
__attribute__((visibility("hidden"))) void *__dso_handle = &__dso_handle;
__attribute__((visibility("hidden"))) int __cxa_atexit(void (*)(void *), void *, void *) { return 0; }
}

#include <stdarg.h>
// Bind directly to the SDK symbol names (glibc headers would rename them).
extern "C" int sdk_vsscanf(const char *, const char *, va_list) __asm__("vsscanf");
// glibc headers redirect sscanf to __isoc23_sscanf; route it to the SDK's vsscanf.
extern "C" __attribute__((visibility("hidden"))) int __isoc23_sscanf(const char *s, const char *fmt, ...) {
    va_list a; va_start(a, fmt);
    int r = sdk_vsscanf(s, fmt, a);
    va_end(a);
    return r;
}

extern "C" long sdk_strtol(const char *, char **, int) __asm__("strtol");
extern "C" unsigned long sdk_strtoul(const char *, char **, int) __asm__("strtoul");
extern "C" __attribute__((visibility("hidden"))) long __isoc23_strtol(const char *s, char **e, int b) {
    return sdk_strtol(s, e, b);
}
extern "C" __attribute__((visibility("hidden"))) unsigned long __isoc23_strtoul(const char *s, char **e, int b) {
    return sdk_strtoul(s, e, b);
}
