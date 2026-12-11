#include "Logger.hpp"
#include "program/sdfile.hpp"
#include <stdio.h>
#include <string.h>

namespace {
    constexpr size_t kSize = 16384;
    char sBuf[kSize];
    size_t sLen = 0;

    constexpr size_t kPend = 16384;
    char sPend[kPend];
    size_t sPendLen = 0;

    volatile int sLock = 0;
    struct Guard {
        Guard() { while (__atomic_exchange_n(&sLock, 1, __ATOMIC_ACQUIRE)) {} }
        ~Guard() { __atomic_store_n(&sLock, 0, __ATOMIC_RELEASE); }
    };

    bool sFileStarted = false;
    size_t sFileBytes = 0;
    constexpr size_t kFileCap = 2 * 1024 * 1024;   // start a new log.txt after 2 MB
    bool sSdOk = false;
    const char *kLogPath = "sd:/LTDTroubleMenu/log.txt";
}

void Logger::log(const char *fmt, va_list args) {
    char line[320];
    int n = vsnprintf(line, sizeof(line), fmt, args);
    if (n <= 0) return;
    size_t len = strlen(line);
    Guard g;
    if (sLen + len >= kSize) {            // drop oldest half
        size_t keep = kSize / 2;
        memmove(sBuf, sBuf + sLen - keep, keep);
        sLen = keep;
    }
    memcpy(sBuf + sLen, line, len);
    sLen += len;
    sBuf[sLen] = 0;
    if (sPendLen + len < kPend) {
        memcpy(sPend + sPendLen, line, len);
        sPendLen += len;
    }
}

void Logger::log(const char *fmt, ...) {
    va_list a; va_start(a, fmt); log(fmt, a); va_end(a);
}

const char *Logger::buffer() { return sBuf; }

size_t Logger::copy(char *out, size_t outSize) {
    if (!outSize) return 0;
    Guard g;
    size_t n = sLen < outSize - 1 ? sLen : outSize - 1;
    memcpy(out, sBuf + (sLen - n), n);
    out[n] = 0;
    return n;
}
void Logger::clear() { Guard g; sLen = 0; sBuf[0] = 0; }
bool Logger::sdOk() { return sSdOk; }

void Logger::flushToSd() {
    static char out[kPend];
    size_t n;
    {
        Guard g;
        n = sPendLen;
        if (n) memcpy(out, sPend, n);
        sPendLen = 0;
    }
    if (!sFileStarted || sFileBytes > kFileCap) {
        const char *hdr = sFileStarted ? "LTD Trouble Menu log (continued - file was full)\n"
                                       : "LTD Trouble Menu log (new session)\n";
        sSdOk = sd::WriteWhole(kLogPath, hdr, strlen(hdr));
        sFileStarted = true;
        sFileBytes = strlen(hdr);
    }
    if (n && sSdOk) { sSdOk = sd::Append(kLogPath, out, n); sFileBytes += n; }
}

// Called by IM_ASSERT (see nvn_imgui_config.h). Logs the first few failures, never aborts.
void ImGuiAssertFailed(const char *expr, const char *file, int line) {
    static int count = 0;
    if (count < 20) {
        const char *base = strrchr(file, '/');
        Logger::log("ImGui check failed (ignored): %s at %s:%d\n", expr, base ? base + 1 : file, line);
    }
    count++;
}
