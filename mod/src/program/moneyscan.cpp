#include "lib.hpp"
#include "moneyscan.hpp"
#include "ltd.hpp"
#include "logger/Logger.hpp"
#include "nx/kernel/svc.h"
#include <stdlib.h>
#include <string.h>

namespace moneyscan {
    bool gAnyCents = false;

    namespace {
        constexpr int kMaxResults = 1 << 18;            // 256K addresses (2 MB, only while searching)
        constexpr size_t kChunk = 4 * 1024 * 1024;      // bytes scanned per frame
        constexpr int kRefinePerFrame = 30000;

        uintptr_t sSmall[kMaxWrite];                     // final matches live here (no heap use)
        uintptr_t *sBig = nullptr;                       // borrowed from the game heap during a search
        uintptr_t *sResults = sSmall;
        int sCount = -1;
        bool sTruncated = false;

        enum class Job { None, Find, Refine } sJob = Job::None;
        u32 sLo = 0, sHi = 0;
        uintptr_t sCur = 0, sEnd = 0, sNextQuery = 0, sTotal = 0, sDone = 0;
        int sRefIdx = 0, sRefOut = 0;
        int sRefines = 0;   // refines done since the last Find

        // cache of the last memory region looked up (results are in address order)
        uintptr_t sRegLo = 0, sRegHi = 0; bool sRegOk = false;
        bool ReadableCached(uintptr_t a) {
            if (a >= sRegLo && a + 4 <= sRegHi) return sRegOk;
            MemoryInfo mi{}; u32 pi = 0;
            if (R_FAILED(svcQueryMemory(&mi, &pi, a))) { sRegLo = sRegHi = 0; return false; }
            sRegLo = mi.addr; sRegHi = mi.addr + mi.size;
            sRegOk = ltd::IsScannableType(mi.type) && (mi.perm & Perm_Rw) == Perm_Rw;
            return sRegOk && a + 4 <= sRegHi;
        }

        bool NextRegion() {
            while (true) {
                MemoryInfo mi{}; u32 pi = 0;
                if (R_FAILED(svcQueryMemory(&mi, &pi, sNextQuery))) return false;
                uintptr_t next = mi.addr + mi.size;
                if (next <= sNextQuery) return false;
                sNextQuery = next;
                if (ltd::IsScannableType(mi.type) && (mi.perm & Perm_Rw) == Perm_Rw && !(mi.perm & Perm_X) && mi.size >= 0x1000) {
                    sCur = mi.addr; sEnd = mi.addr + mi.size;
                    return true;
                }
            }
        }

        bool EnsureBig() {
            if (!sBig) sBig = (uintptr_t *) malloc(sizeof(uintptr_t) * kMaxResults);
            if (!sBig) { Logger::log("Money search: not enough memory for the result list\n"); return false; }
            sResults = sBig;
            return true;
        }

        // Once few enough matches remain, move them to the static table and give the memory back.
        void Compact() {
            if (sResults == sBig && sBig && sCount >= 0 && sCount <= kMaxWrite) {
                for (int i = 0; i < sCount; i++) sSmall[i] = sBig[i];
                sResults = sSmall;
                free(sBig); sBig = nullptr;
            }
        }

        void SetRange(u32 cents) {
            sLo = cents;
            sHi = (gAnyCents && cents % 100 == 0) ? cents + 99 : cents;
        }
    }

    void Start(u32 cents) {
        if (sJob != Job::None) return;
        if (!EnsureBig()) return;
        sCount = 0; sTruncated = false; sDone = 0; sTotal = 0; sRefines = 0;
        SetRange(cents);
        uintptr_t q = 0;
        while (true) {
            MemoryInfo mi{}; u32 pi = 0;
            if (R_FAILED(svcQueryMemory(&mi, &pi, q))) break;
            uintptr_t next = mi.addr + mi.size;
            if (next <= q) break;
            if (ltd::IsScannableType(mi.type) && (mi.perm & Perm_Rw) == Perm_Rw && !(mi.perm & Perm_X)) sTotal += mi.size;
            q = next;
        }
        sNextQuery = 0;
        sJob = NextRegion() ? Job::Find : Job::None;
        Logger::log("Money search for %u.%02u%s started\n", cents / 100, cents % 100, sHi != sLo ? " (any cents)" : "");
    }

    void Refine(u32 cents) {
        if (sCount <= 0 || sJob != Job::None) return;
        SetRange(cents);
        sRefIdx = 0; sRefOut = 0; sRegLo = sRegHi = 0;
        sJob = Job::Refine;
        Logger::log("Money refine %u.%02u over %d matches\n", cents / 100, cents % 100, sCount);
    }

    void Step() {
        if (sJob == Job::Find) {
            size_t budget = kChunk;
            while (budget > 0) {
                if (sCur >= sEnd) {
                    if (NextRegion()) continue;
                    sJob = Job::None;
                    Logger::log("Money search done: %d matches%s\n", sCount, sTruncated ? " (list full)" : "");
                    Compact();
                    return;
                }
                size_t n = sEnd - sCur < budget ? sEnd - sCur : budget;
                if (!ltd::IsReadable((void *) sCur, n)) { sCur += n; sDone += n; budget -= n; continue; }
                const u32 *w = (const u32 *) sCur;
                size_t cnt = n / 4;
                u32 lo = sLo, span = sHi - sLo;
                for (size_t i = 0; i < cnt; i++) {
                    if (w[i] - lo <= span) {
                        if (sCount < kMaxResults) sResults[sCount++] = sCur + i * 4;
                        else sTruncated = true;
                    }
                }
                sCur += n; sDone += n; budget -= n;
            }
        } else if (sJob == Job::Refine) {
            sRegLo = sRegHi = 0;   // memory can change between frames: never trust last frame's lookup
            int end = sRefIdx + kRefinePerFrame;
            if (end > sCount) end = sCount;
            u32 lo = sLo, span = sHi - sLo;
            for (; sRefIdx < end; sRefIdx++) {
                uintptr_t a = sResults[sRefIdx];
                if (ReadableCached(a) && *(u32 *) a - lo <= span) sResults[sRefOut++] = a;
            }
            if (sRefIdx >= sCount) {
                Logger::log("Money refine done: %d -> %d matches\n", sCount, sRefOut);
                sCount = sRefOut;
                sTruncated = false;
                sRefines++;
                sJob = Job::None;
                Compact();
            }
        }
    }

    bool Running() { return sJob != Job::None; }
    float Progress() {
        if (sJob == Job::Refine) return sCount ? (float) sRefIdx / (float) sCount : 0.f;
        return sTotal ? (float) sDone / (float) sTotal : 0.f;
    }

    void Reset() {
        sCount = -1; sJob = Job::None; sTruncated = false;
        sResults = sSmall;
        if (sBig) { free(sBig); sBig = nullptr; }
    }
    int Count() { return sCount; }
    bool Truncated() { return sTruncated; }
    uintptr_t Address(int i) { return (i >= 0 && i < sCount) ? sResults[i] : 0; }

    bool SetAll(u32 cents) {
        if (sCount <= 0 || sCount > kMaxWrite || sJob != Job::None) return false;
        for (int i = 0; i < sCount; i++) {
            uintptr_t a = sResults[i];
            if (ltd::IsReadable((void *) a, 4)) *(u32 *) a = cents;
        }
        Logger::log("Money set to %u.%02u at %d address(es)\n", cents / 100, cents % 100, sCount);
        return true;
    }

    bool Has() { return sJob == Job::None && sCount >= 1 && sCount <= kMaxWrite && sRefines >= 1; }

    bool Read(u32 *cents) {
        if (sJob != Job::None || sCount < 1 || !ltd::IsReadable((void *) sResults[0], 4)) return false;
        *cents = *(u32 *) sResults[0];
        return true;
    }

    int Locations(size_t *sizes, uintptr_t *offs, int max) {
        int n = 0;
        for (int i = 0; i < sCount && n < max; i++) {
            MemoryInfo mi{}; u32 pi = 0;
            if (R_FAILED(svcQueryMemory(&mi, &pi, sResults[i]))) continue;
            sizes[n] = mi.size; offs[n] = sResults[i] - mi.addr; n++;
        }
        return n;
    }

    // Several memory regions can have the same size, so a saved (size, offset) can point into more
    // than one place. Collect every candidate, then keep the value most saved locations agree on.
    int Restore(const size_t *sizes, const uintptr_t *offs, int n) {
        if (n <= 0 || sJob != Job::None) return 0;
        Reset();
        if (n > kMaxWrite) n = kMaxWrite;
        constexpr int kPer = 16;
        uintptr_t cand[kMaxWrite][kPer]; int nc[kMaxWrite] = {};
        for (int k = 0; k < n; k++) {
            uintptr_t q = 0;
            while (nc[k] < kPer) {
                MemoryInfo mi{}; u32 pi = 0;
                if (R_FAILED(svcQueryMemory(&mi, &pi, q))) break;
                uintptr_t next = mi.addr + mi.size;
                if (next <= q) break;
                if (mi.size == sizes[k] && offs[k] + 4 <= mi.size && (mi.perm & Perm_Rw) == Perm_Rw &&
                    ltd::IsScannableType(mi.type)) {
                    uintptr_t a = mi.addr + offs[k];
                    if (*(u32 *) a <= 99999999u) cand[k][nc[k]++] = a;
                }
                q = next;
            }
        }
        // value supported by the most saved locations (each location votes once per distinct value)
        u32 best = 0; int bestVotes = 0;
        for (int k = 0; k < n; k++)
            for (int c = 0; c < nc[k]; c++) {
                u32 v = *(u32 *) cand[k][c];
                int votes = 0;
                for (int j = 0; j < n; j++)
                    for (int d = 0; d < nc[j]; d++) if (*(u32 *) cand[j][d] == v) { votes++; break; }
                if (votes > bestVotes) { bestVotes = votes; best = v; }
            }
        // need agreement from at least half the saved copies (and 2 if more than one was saved)
        if (bestVotes == 0 || bestVotes * 2 < n || (n > 1 && bestVotes < 2)) {
            Logger::log("Money locations didn't match this session - find it again\n");
            return 0;
        }
        int found = 0;
        for (int k = 0; k < n && found < kMaxWrite; k++)
            for (int c = 0; c < nc[k]; c++)
                if (*(u32 *) cand[k][c] == best) { sResults[found++] = cand[k][c]; break; }
        sCount = found; sRefines = 1; sJob = Job::None;
        Logger::log("Money locations restored: %d of %d (current %u.%02u)\n", found, n, best / 100, best % 100);
        return found;
    }
}
