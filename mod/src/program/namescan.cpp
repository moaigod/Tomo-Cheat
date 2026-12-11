#include "lib.hpp"
#include "namescan.hpp"
#include "ltd.hpp"
#include "logger/Logger.hpp"
#include "nx/kernel/svc.h"
#include <string.h>
#include <stdio.h>

namespace namescan {

    uintptr_t gTableBase = 0;
    bool gAutoPicked = false;
    u32 gTableStride = 0;

    namespace {
        constexpr int kMaxCandidates = 48;
        constexpr int kRing = 64;
        constexpr size_t kChunk = 1 * 1024 * 1024;   // bytes scanned per frame (keep the game smooth)
        constexpr u32 kMaxStride = 0x4000;

        Candidate sCands[kMaxCandidates];
        int sCandCount = 0;
        int sExpected = 0;   // number of Mii slots in use

        int Score(uintptr_t base, u32 stride, int count) {
            int sc = 0;
            if (stride == 0x40) sc += 400;                        // WString32, the save's name format
            if (sExpected > 0) {
                int d = count - sExpected; if (d < 0) d = -d;
                sc += d * 30 < 300 ? 300 - d * 30 : 0;            // about as many entries as Miis
            } else sc += count;
            // names are mostly plain letters
            int letters = 0, total = 0;
            for (int i = 0; i < count && i < 8; i++) {
                const u16 *w = (const u16 *) (base + (uintptr_t) i * stride);
                for (int k = 0; k < 32 && w[k]; k++) {
                    total++;
                    u16 c = w[k];
                    if (((c | 32) >= 'a' && (c | 32) <= 'z') || c == ' ' || (c >= 0xC0 && c <= 0x24F) ||
                        (c >= 0x3041 && c <= 0x30FF)) letters++;
                }
            }
            if (total) sc += letters * 200 / total;
            // Mii names are (nearly always) different from each other; junk lists repeat one string.
            int n = count < 8 ? count : 8, distinct = 0;
            for (int i = 0; i < n; i++) {
                const u16 *a = (const u16 *) (base + (uintptr_t) i * stride);
                bool dup = false;
                for (int j = 0; j < i && !dup; j++) {
                    const u16 *b = (const u16 *) (base + (uintptr_t) j * stride);
                    int k = 0; while (k < 32 && a[k] && a[k] == b[k]) k++;
                    dup = (k < 32 && a[k] == b[k]);
                }
                distinct += !dup;
            }
            if (n > 0) sc += distinct * 200 / n;
            if (n >= 3 && distinct == 1) sc -= 600;
            return sc;
        }

        bool sRunning = false;
        Mode sMode;
        uintptr_t sCur = 0, sEnd = 0;          // current region being scanned
        uintptr_t sNextQuery = 0;              // whole-heap: next address to query
        uintptr_t sTotal = 0, sDone = 0;

        uintptr_t sRing[kRing];
        int sRingPos = 0;

        // Characters a Mii name can plausibly contain. Deliberately excludes U+3400..U+4DFF etc.,
        // which is where the high halves of common float values (1.0 = 0x3F80, 2.0 = 0x4000) land.
        bool NameChar(u16 c, bool *alnum) {
            if (c >= 0x20 && c < 0x7F) {
                if ((c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'z')) *alnum = true;
                return true;
            }
            if (c >= 0xC0 && c <= 0x24F && c != 0xD7 && c != 0xF7) { *alnum = true; return true; }  // Latin
            if (c >= 0x3041 && c <= 0x30FF) { *alnum = true; return true; }   // hiragana / katakana
            if (c >= 0x4E00 && c <= 0x9FFF) { *alnum = true; return true; }   // CJK
            if (c >= 0xAC00 && c <= 0xD7A3) { *alnum = true; return true; }   // Hangul
            if (c >= 0xFF01 && c <= 0xFF5E) { *alnum = true; return true; }   // fullwidth
            if (c == 0x3000 || c == 0x30FC || c == 0x2019 || c == 0x266A || c == 0x2665) return true;
            return false;
        }

        // "Name-like": 2..31 valid characters, NUL-terminated, at least one letter/digit.
        int NameLike(const u16 *p, size_t maxUnits) {
            int n = 0; bool alnum = false;
            while ((size_t) n < maxUnits && p[n]) {
                if (!NameChar(p[n], &alnum)) return 0;
                n++;
            }
            if (n < 2 || n > 31 || (size_t) n >= maxUnits || !alnum) return 0;
            // Single-byte ASCII text read as UTF-16 (e.g. "colon" -> {6300}{6C6F}{6E6F}): every non-ASCII
            // unit has both bytes in printable ASCII (or a 0 low byte). Real names don't look like that.
            int nonAscii = 0, asciiPairs = 0;
            for (int i = 0; i < n; i++) {
                u16 c = p[i];
                if (c < 0x80) continue;
                nonAscii++;
                u8 lo = c & 0xFF, hi = c >> 8;
                if (hi >= 0x20 && hi < 0x7F && ((lo >= 0x20 && lo < 0x7F) || lo == 0)) asciiPairs++;
            }
            if (nonAscii > 0 && asciiPairs * 2 >= nonAscii) return 0;
            // Two non-ASCII "characters" that together form a readable address are a pointer, not a name
            // (e.g. 0x840C9E30 reads as {9E30}{840C}).
            // Short "strings" that are really pointers: 0x21_81BBCAD0 reads as {CAD0}{81BB}"!".
            // Check both the 32-bit and the 64-bit interpretation of the first units.
            if (n <= 4 && maxUnits >= 4) {
                uintptr_t v32 = (uintptr_t) p[0] | ((uintptr_t) p[1] << 16);
                uintptr_t v64 = v32 | ((uintptr_t) p[2] << 32) | ((uintptr_t) p[3] << 48);
                if ((v64 >= 0x10000 && ltd::IsReadable((void *) v64, 1)) ||
                    (n == 2 && v32 >= 0x10000 && ltd::IsReadable((void *) v32, 1))) return 0;
            }
            return n;
        }

        bool PlausibleAt(uintptr_t a) {
            if (!ltd::IsReadable((void *) a, 64)) return false;
            return NameLike((const u16 *) a, 32) > 0;
        }

        // Preview text for the candidate list: non-ASCII shown as {XXXX} because the menu font
        // can't draw it (lets the user report what the characters actually are).
        void PreviewOf(uintptr_t a, char *out, size_t n) {
            const u16 *w = (const u16 *) a;
            size_t o = 0;
            for (int i = 0; i < 32 && w[i] && o + 8 < n; i++) {
                if (w[i] < 0x80) out[o++] = (char) w[i];
                else o += snprintf(out + o, n - o, "{%04X}", w[i]);
            }
            out[o] = 0;
        }

        void Utf8Of(uintptr_t a, char *out, size_t n) {
            const u16 *w = (const u16 *) a;
            size_t o = 0;
            for (int i = 0; i < 32 && w[i] && o + 4 < n; i++) {
                u32 c = w[i];
                if (c < 0x80) out[o++] = (char) c;
                else if (c < 0x800) { out[o++] = 0xC0 | (c >> 6); out[o++] = 0x80 | (c & 0x3F); }
                else { out[o++] = 0xE0 | (c >> 12); out[o++] = 0x80 | ((c >> 6) & 0x3F); out[o++] = 0x80 | (c & 0x3F); }
            }
            out[o] = 0;
        }

        bool Known(uintptr_t base, u32 stride) {
            for (int i = 0; i < sCandCount; i++) {
                auto &c = sCands[i];
                if (c.stride != stride) continue;
                if (base >= c.base && base < c.base + (uintptr_t) stride * (c.count + 1) &&
                    (base - c.base) % stride == 0) return true;
            }
            return false;
        }

        void AddCandidate(uintptr_t any, u32 stride) {
            if (Known(any, stride)) return;
            // walk back to the first entry, then count forward
            uintptr_t base = any;
            for (int i = 0; i < 80 && base >= stride && PlausibleAt(base - stride); i++) base -= stride;
            int count = 0;
            while (count < 80 && PlausibleAt(base + (uintptr_t) count * stride)) count++;
            if (count < 3) return;

            Candidate c{};
            c.base = base; c.stride = stride; c.count = count;
            c.score = Score(base, stride, count);
            size_t o = 0;
            for (int i = 0; i < count && i < 5 && o + 40 < sizeof(c.preview); i++) {
                char s[96]; PreviewOf(base + (uintptr_t) i * stride, s, sizeof(s));
                o += snprintf(c.preview + o, sizeof(c.preview) - o, i ? ", %s" : "%s", s);
            }
            if (sCandCount < kMaxCandidates) sCands[sCandCount++] = c;
            else {
                // replace the weakest
                int w = 0;
                for (int i = 1; i < kMaxCandidates; i++) if (sCands[i].score < sCands[w].score) w = i;
                if (sCands[w].score < c.score) sCands[w] = c;
            }
        }

        void OnString(uintptr_t a) {
            // look for a, a-d, a-2d all being string starts
            for (int k = 0; k < kRing; k++) {
                uintptr_t p = sRing[k];
                if (!p || p >= a) continue;
                uintptr_t d = a - p;
                if (d < 4 || d > kMaxStride || (d & 1)) continue;
                uintptr_t pp = p - d;
                for (int j = 0; j < kRing; j++) {
                    if (sRing[j] == pp) { AddCandidate(pp, (u32) d); break; }
                }
            }
            sRing[sRingPos] = a;
            sRingPos = (sRingPos + 1) % kRing;
        }

        void ScanRange(uintptr_t from, uintptr_t to) {
            const u16 *w = (const u16 *) from;
            size_t units = (to - from) / 2;
            for (size_t i = 1; i + 1 < units; i++) {
                if (w[i] == 0 || w[i - 1] != 0) continue;
                int n = NameLike(w + i, units - i < 32 ? units - i : 32);
                if (n) {
                    OnString(from + i * 2);
                    i += n;
                }
            }
        }

        bool NextHeapRegion() {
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
    }

    void Start(Mode mode, int expected) {
        sExpected = expected;
        sCandCount = 0;
        memset(sRing, 0, sizeof(sRing));
        sRingPos = 0;
        sMode = mode;
        sDone = 0;
        if (mode == Mode::MiiManager) {
            uintptr_t mgr = (uintptr_t) ltd::GetMiiMgr();
            if (!mgr) { Logger::log("Name scan: Mii manager not found\n"); sRunning = false; return; }
            MemoryInfo mi{}; u32 pi = 0;
            svcQueryMemory(&mi, &pi, mgr);
            sCur = mgr;
            uintptr_t regionEnd = mi.addr + mi.size;
            sEnd = mgr + 0x400000 < regionEnd ? mgr + 0x400000 : regionEnd;
            sTotal = sEnd - sCur;
        } else {
            sNextQuery = 0;
            sTotal = 0;
            // measure total for the progress bar
            uintptr_t q = 0;
            while (true) {
                MemoryInfo mi{}; u32 pi = 0;
                if (R_FAILED(svcQueryMemory(&mi, &pi, q))) break;
                uintptr_t next = mi.addr + mi.size;
                if (next <= q) break;
                if (ltd::IsScannableType(mi.type) && (mi.perm & Perm_Rw) == Perm_Rw && !(mi.perm & Perm_X)) sTotal += mi.size;
                q = next;
            }
            if (!NextHeapRegion()) { sRunning = false; return; }
        }
        sRunning = true;
        Logger::log("Name scan started (%s, %u MB)\n", mode == Mode::MiiManager ? "Mii manager" : "whole heap",
                    (unsigned) (sTotal >> 20));
    }

    void Step() {
        if (!sRunning) return;
        size_t budget = kChunk;
        while (budget > 0) {
            if (sCur >= sEnd) {
                if (sMode == Mode::WholeHeap && NextHeapRegion()) continue;
                sRunning = false;
                Logger::log("Name scan done: %d candidate tables\n", sCandCount);
                // best first
                for (int i = 0; i < sCandCount; i++)
                    for (int j = i + 1; j < sCandCount; j++)
                        if (sCands[j].score > sCands[i].score) { auto t = sCands[i]; sCands[i] = sCands[j]; sCands[j] = t; }
                return;
            }
            size_t n = sEnd - sCur < budget ? sEnd - sCur : budget;
            if (ltd::IsReadable((void *) sCur, n)) ScanRange(sCur, sCur + n);
            sCur += n; sDone += n; budget -= n;
        }
    }

    bool Running() { return sRunning; }
    float Progress() { return sTotal ? (float) sDone / (float) sTotal : 0.f; }
    int CandidateCount() { return sCandCount; }
    const Candidate &GetCandidate(int i) { return sCands[i]; }

    void Use(const Candidate &c) {
        gTableBase = c.base; gTableStride = c.stride; gAutoPicked = false;
        Logger::log("Using name table %p stride 0x%x (mgr offset %lx)\n", (void *) c.base, c.stride,
                    (long) TableOffsetFromMiiMgr());
    }

    bool Validate(uintptr_t base, u32 stride, const bool *valid, int n, int shift) {
        if (!base || !stride) return false;
        int checked = 0;
        for (int i = 0; i < n; i++) {
            if (!valid[i]) continue;
            int slot = i + shift;
            if (slot < 0 || !PlausibleAt(base + (uintptr_t) slot * stride)) return false;
            checked++;
        }
        return checked > 0;
    }

    bool RegionLocation(uintptr_t *regOff, size_t *regSize) {
        if (!gTableBase) return false;
        MemoryInfo mi{}; u32 pi = 0;
        if (R_FAILED(svcQueryMemory(&mi, &pi, gTableBase))) return false;
        *regOff = gTableBase - mi.addr;
        *regSize = mi.size;
        return true;
    }

    bool Restore(intptr_t mgrOff, size_t regSize, uintptr_t regOff, u32 stride,
                 const bool *valid, int n, int shift) {
        uintptr_t mgr = (uintptr_t) ltd::GetMiiMgr();
        if (mgr && mgrOff && Validate(mgr + mgrOff, stride, valid, n, shift)) {
            gTableBase = mgr + mgrOff; gTableStride = stride;
            Logger::log("Name list restored (Mii-manager offset)\n");
            return true;
        }
        if (regSize) {
            uintptr_t q = 0;
            while (true) {
                MemoryInfo mi{}; u32 pi = 0;
                if (R_FAILED(svcQueryMemory(&mi, &pi, q))) break;
                uintptr_t next = mi.addr + mi.size;
                if (next <= q) break;
                if (mi.size == regSize && regOff < mi.size && Validate(mi.addr + regOff, stride, valid, n, shift)) {
                    gTableBase = mi.addr + regOff; gTableStride = stride;
                    Logger::log("Name list restored (memory region)\n");
                    return true;
                }
                q = next;
            }
        }
        return false;
    }

    int AutoPick() {
        if (sCandCount == 0) return -1;
        int best = 0;
        for (int i = 1; i < sCandCount; i++) if (sCands[i].score > sCands[best].score) best = i;
        Use(sCands[best]); gAutoPicked = true;
        return best;
    }

    intptr_t TableOffsetFromMiiMgr() {
        uintptr_t mgr = (uintptr_t) ltd::GetMiiMgr();
        if (!mgr || !gTableBase) return 0;
        return (intptr_t) (gTableBase - mgr);
    }

    bool ReadName(int slot, char *out, size_t outSize) {
        out[0] = 0;
        if (!gTableBase) return false;
        uintptr_t a = gTableBase + (uintptr_t) slot * gTableStride;
        if (!PlausibleAt(a)) return false;
        Utf8Of(a, out, outSize);
        return out[0] != 0;
    }
}
