// Host stress tests for the LTD Trouble Menu's scanners, logger and settings parser.
// The real source files are compiled against a fake Switch memory map built from mmap'd pages,
// so "unmapping" a region really makes it unreadable: any stray read crashes the test (ASan/SEGV).
#include "types.h"
#include "nx/kernel/svc.h"
#include "ltd.hpp"
#include "program/sdfile.hpp"
#include "logger/Logger.hpp"
#include "namescan.hpp"
#include "moneyscan.hpp"
#include "settings.hpp"
#include <sys/mman.h>
#include <algorithm>
#include <atomic>
#include <map>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>

// ---------------------------------------------------------------- fake memory map
struct Region { uintptr_t addr; size_t size; u32 type; u32 perm; };
static std::vector<Region *> gRegions;   // sorted by address; Region objects never move
static std::mutex gRegLock;
static uintptr_t gMiiMgr = 0;

static Region &AddRegion(size_t size, u32 type = 5, u32 perm = Perm_Rw) {
    void *p = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    assert(p != MAP_FAILED);
    std::lock_guard<std::mutex> g(gRegLock);
    auto *r = new Region{(uintptr_t) p, size, type, perm};
    gRegions.push_back(r);
    std::sort(gRegions.begin(), gRegions.end(), [](auto *a, auto *b) { return a->addr < b->addr; });
    return *r;
}

static void Unmap(uintptr_t addr) {      // region becomes unreadable for real
    std::lock_guard<std::mutex> g(gRegLock);
    for (auto *r : gRegions) if (r->addr == addr) { mprotect((void *) r->addr, r->size, PROT_NONE); r->type = 0; r->perm = 0; }
}

static void FreeAll() {
    std::lock_guard<std::mutex> g(gRegLock);
    for (auto *r : gRegions) { munmap((void *) r->addr, r->size); delete r; }
    gRegions.clear();
}

Result svcQueryMemory(MemoryInfo *mi, u32 *pi, u64 addr) {
    std::lock_guard<std::mutex> g(gRegLock);
    *pi = 0;
    memset(mi, 0, sizeof(*mi));
    if (addr >= (1ull << 47)) return 1;
    uintptr_t gapStart = 0;
    for (auto *r : gRegions) {
        if (addr >= r->addr && addr < r->addr + r->size) {
            mi->addr = r->addr; mi->size = r->size; mi->type = r->type; mi->perm = r->perm;
            return 0;
        }
        if (addr < r->addr) { mi->addr = gapStart > addr ? addr : gapStart; mi->size = r->addr - mi->addr; return 0; }
        gapStart = r->addr + r->size;
    }
    mi->addr = gapStart; mi->size = (1ull << 47) - gapStart;
    return 0;
}

// Same logic as the mod's ltd::IsReadable / IsScannableType.
namespace ltd {
    void *GetMiiMgr() { return (void *) gMiiMgr; }
    bool IsReadable(const void *p, size_t size) {
        uintptr_t a = (uintptr_t) p;
        if (a < 0x1000) return false;
        uintptr_t end = a + size;
        while (a < end) {
            MemoryInfo mi{}; u32 pi = 0;
            if (R_FAILED(svcQueryMemory(&mi, &pi, a))) return false;
            if (!(mi.perm & Perm_R) || mi.type == 0) return false;
            uintptr_t next = mi.addr + mi.size;
            if (next <= a) return false;
            a = next;
        }
        return true;
    }
    bool IsScannableType(u32 type) {
        switch (type & 0xFF) {
            case 0x02: case 0x04: case 0x05: case 0x07: case 0x09: case 0x0B: return true;
            default: return false;
        }
    }
}

// ---------------------------------------------------------------- fake SD card
static std::map<std::string, std::string> gFiles;
static std::mutex gFileLock;
namespace sd {
    bool Ready() { return true; }
    bool WriteWhole(const char *path, const void *d, size_t n) {
        std::lock_guard<std::mutex> g(gFileLock); gFiles[path].assign((const char *) d, n); return true;
    }
    bool Append(const char *path, const void *d, size_t n) {
        std::lock_guard<std::mutex> g(gFileLock); gFiles[path].append((const char *) d, n); return true;
    }
    long ReadWhole(const char *path, void *buf, size_t max) {
        std::lock_guard<std::mutex> g(gFileLock);
        auto it = gFiles.find(path); if (it == gFiles.end()) return -1;
        size_t n = std::min(max, it->second.size()); memcpy(buf, it->second.data(), n); return (long) n;
    }
}

// ---------------------------------------------------------------- helpers
static int gFail = 0;
#define CHECK(c, ...) do { if (!(c)) { gFail++; printf("  FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void PutU16(uintptr_t a, const std::u16string &s) {
    memcpy((void *) a, s.data(), s.size() * 2);
    u16 z = 0; memcpy((void *) (a + s.size() * 2), &z, 2);
}

static void FillJunk(Region &r, std::mt19937_64 &rng, const std::vector<Region *> &targets) {
    // mix of random bytes, zeros, floats, pointers into other regions and misaligned ASCII
    u8 *b = (u8 *) r.addr;
    size_t i = 0;
    while (i + 0x200 < r.size) {
        int kind = rng() % 6;
        size_t len = 0x40 + rng() % 0x180;
        switch (kind) {
            case 0: for (size_t k = 0; k < len; k++) b[i + k] = (u8) rng(); break;
            case 1: memset(b + i, 0, len); break;
            case 2: for (size_t k = 0; k + 4 <= len; k += 4) { float f = (float) (rng() % 100) * 0.5f; memcpy(b + i + k, &f, 4); } break;
            case 3: for (size_t k = 0; k + 8 <= len; k += 8) {   // pointers (the "{9E30}{840C}" pattern)
                        auto *t = targets[rng() % targets.size()];
                        uint64_t p = t->addr + (rng() % t->size & ~7ull); memcpy(b + i + k, &p, 8); } break;
            case 4: { const char *w[] = {"colon", "peso", "escudo", "dollar", "pound", "rupee", "krona", "franc"};
                      size_t o = 1; for (int k = 0; k < 8 && o + 8 < len; k++) { const char *wd = w[rng() % 8];
                      size_t l = strlen(wd); memcpy(b + i + o, wd, l); o += l + 1; } } break;
            case 5: { std::u16string jp = u"インコ"; for (size_t k = 0; k + 0x40 <= len; k += 0x40) PutU16((uintptr_t) b + i + k, jp); } break;
        }
        i += len;
    }
}

// ---------------------------------------------------------------- tests
static void TestNameScan(int seed, bool unmapMidway) {
    std::mt19937_64 rng(seed);
    auto &mgr = AddRegion(0x100000);
    gMiiMgr = mgr.addr + 0x6d0;
    std::vector<Region *> heaps;
    for (int i = 0; i < 6; i++) heaps.push_back(&AddRegion((1 + rng() % 8) * 0x100000));
    heaps.push_back(&AddRegion(0x40000, 0x06));   // shared memory: must be skipped
    heaps.push_back(&AddRegion(0x40000, 0x01));   // IO: must be skipped
    std::vector<Region *> all = heaps; all.push_back(&mgr);
    for (auto *r : all) if (r->type == 5) FillJunk(*r, rng, all);

    // plant the real table: 6 names, stride 0x40, preceded by a zero
    Region *home = heaps[rng() % 6];
    uintptr_t base = (home->addr + 0x1000 + (rng() % (home->size / 2))) & ~0x3ull;
    memset((void *) (base - 0x40), 0, 0x40 * 8);
    const char16_t *names[] = {u"Craig", u"Tweek", u"Clyde", u"Tolkien", u"Kenny", u"Butters"};
    for (int i = 0; i < 6; i++) PutU16(base + i * 0x40, names[i]);

    namescan::Start(namescan::Mode::WholeHeap, 6);
    int steps = 0;
    while (namescan::Running() && steps < 100000) {
        namescan::Step();
        if (unmapMidway && steps == 2) Unmap(heaps[(seed + 1) % 6]->addr == home->addr ? heaps[(seed + 2) % 6]->addr
                                                                                         : heaps[(seed + 1) % 6]->addr);
        steps++;
    }
    CHECK(!namescan::Running(), "scan didn't finish");
    int pick = namescan::AutoPick();
    CHECK(pick >= 0, "no candidate picked (seed %d)", seed);
    CHECK(namescan::gTableBase == base, "picked wrong table (seed %d): got %p want %p", seed,
          (void *) namescan::gTableBase, (void *) base);
    if (namescan::gTableBase != base && seed < 3)
        for (int i = 0; i < namescan::CandidateCount() && i < 4; i++) {
            auto &c = namescan::GetCandidate(i);
            printf("     cand %d: [%d x 0x%x s%d] %s%s\n", i, c.count, c.stride, c.score, c.preview, c.base == base ? "  <-- real" : "");
        }
    char buf[64];
    if (namescan::gTableBase == base) {
        CHECK(namescan::ReadName(3, buf, sizeof buf) && !strcmp(buf, "Tolkien"), "ReadName wrong: %s", buf);
        // save + restore by region
        uintptr_t ro; size_t rs;
        CHECK(namescan::RegionLocation(&ro, &rs), "no region location");
        bool valid[70] = {}; for (int i = 0; i < 6; i++) valid[i] = true;
        namescan::gTableBase = 0;
        CHECK(namescan::Restore(0, rs, ro, 0x40, valid, 70, 0), "restore by region failed");
        CHECK(namescan::gTableBase == base, "restore found wrong place");
        // a bogus saved location must be rejected, not used
        namescan::gTableBase = 0;
        CHECK(!namescan::Restore(0x123456, rs, (ro + 0x2000) % rs, 0x40, valid, 70, 0) ||
              namescan::Validate(namescan::gTableBase, 0x40, valid, 70, 0), "bogus restore accepted");
    }
    // reading past the end / unmapped must just fail
    namescan::gTableBase = heaps[0]->addr + heaps[0]->size - 0x10; namescan::gTableStride = 0x40;
    CHECK(!namescan::ReadName(5, buf, sizeof buf), "ReadName beyond region succeeded");
    namescan::gTableBase = 0;
    FreeAll();
}

static void TestMoney(int seed, bool unmapMidway) {
    std::mt19937_64 rng(seed);
    std::vector<Region *> heaps;
    for (int i = 0; i < 5; i++) heaps.push_back(&AddRegion((1 + rng() % 6) * 0x100000));
    for (auto *r : heaps) FillJunk(*r, rng, heaps);
    const u32 money = 123456 + seed;     // 1234.56
    std::vector<uintptr_t> copies;
    for (int i = 0; i < 7; i++) {
        auto *r = heaps[rng() % heaps.size()];
        uintptr_t a = (r->addr + (rng() % (r->size - 8))) & ~3ull;
        if (std::find(copies.begin(), copies.end(), a) != copies.end()) { i--; continue; }
        copies.push_back(a); *(u32 *) a = money;
    }
    // decoys: same value that won't follow the change
    for (int i = 0; i < 40; i++) { auto *r = heaps[rng() % heaps.size()];
        uintptr_t a = (r->addr + (rng() % (r->size - 8))) & ~3ull;
        if (std::find(copies.begin(), copies.end(), a) == copies.end()) *(u32 *) a = money; }

    moneyscan::Reset();
    moneyscan::Start(money);
    int steps = 0;
    while (moneyscan::Running() && steps < 100000) { moneyscan::Step(); steps++; }
    CHECK(moneyscan::Count() >= 7, "find missed copies: %d", moneyscan::Count());

    const u32 money2 = money - 2550;
    for (auto a : copies) *(u32 *) a = money2;
    // an unmapped region during refine must be skipped, not read
    Region *gone = nullptr;
    if (unmapMidway) {
        for (auto *r : heaps) { bool hasCopy = false;
            for (auto a : copies) if (a >= r->addr && a < r->addr + r->size) hasCopy = true;
            if (!hasCopy) { gone = r; break; } }
        if (gone) Unmap(gone->addr);
    }
    moneyscan::Refine(money2);
    steps = 0;
    while (moneyscan::Running() && steps < 100000) { moneyscan::Step(); steps++; }
    CHECK(moneyscan::Count() == 7, "refine left %d (want 7)", moneyscan::Count());
    CHECK(moneyscan::Has(), "not marked found");
    u32 v = 0;
    CHECK(moneyscan::Read(&v) && v == money2, "read %u want %u", v, money2);
    CHECK(moneyscan::SetAll(99999999), "SetAll refused");
    for (auto a : copies) CHECK(*(u32 *) a == 99999999, "copy not written");

    size_t sz[8]; uintptr_t of[8];
    int n = moneyscan::Locations(sz, of, 8);
    CHECK(n == 7, "locations %d", n);
    moneyscan::Reset();
    int r = moneyscan::Restore(sz, of, n);
    CHECK(r == 7, "restore found %d", r);
    moneyscan::Reset();
    FreeAll();
}

static void TestMoneyTruncation() {
    auto &r = AddRegion(4 * 1024 * 1024);          // 1M u32s all matching -> more than the 256K list
    for (size_t i = 0; i < r.size / 4; i++) ((u32 *) r.addr)[i] = 500;
    moneyscan::Reset();
    moneyscan::Start(500);
    while (moneyscan::Running()) moneyscan::Step();
    CHECK(moneyscan::Truncated(), "truncation not reported");
    CHECK(moneyscan::Count() == (1 << 18), "count %d", moneyscan::Count());
    CHECK(!moneyscan::SetAll(1), "SetAll allowed with huge list");
    moneyscan::Refine(501);                       // nothing matches
    while (moneyscan::Running()) moneyscan::Step();
    CHECK(moneyscan::Count() == 0, "refine to 0 gave %d", moneyscan::Count());
    CHECK(!moneyscan::Has(), "Has with 0");
    moneyscan::Reset();
    FreeAll();
}

static void TestLoggerThreads() {
    std::atomic<bool> stop{false};
    std::vector<std::thread> ts;
    for (int t = 0; t < 4; t++)
        ts.emplace_back([t, &stop] {
            std::mt19937 rng(t);
            for (int i = 0; i < 40000; i++) {
                char s[300]; int n = rng() % 290; memset(s, 'a' + t, n); s[n] = 0;
                Logger::log("%d:%s %%s %%n\n", i, s);    // literal %s/%n in output must stay literal
            }
        });
    std::thread reader([&] {
        static char buf[16384];
        while (!stop) {
            size_t n = Logger::copy(buf, sizeof buf);
            if (n >= sizeof buf || buf[n] != 0) { gFail++; printf("  FAIL logger copy unterminated\n"); break; }
            Logger::flushToSd();
        }
    });
    for (auto &t : ts) t.join();
    stop = true; reader.join();
    Logger::flushToSd();
    std::lock_guard<std::mutex> g(gFileLock);
    size_t sz = gFiles["sd:/LTDTroubleMenu/log.txt"].size();
    CHECK(sz > 0 && sz < 3 * 1024 * 1024, "log file size %zu (cap 2MB + one flush)", sz);
}

static void TestSettingsFuzz() {
    std::mt19937_64 rng(7);
    const char *keys[] = {"scale", "winw", "winh", "nameoff", "namestride", "nameregoff", "nameregsize",
                          "nameshift", "retry", "money", "junk", ""};
    const char *vals[] = {"1.5", "-1", "nan", "inf", "1e30", "0x40", "0x7", "99999999999999999999", "", "abc",
                          "0x10:0x4,0x20:0x8", "0x10:0x40", ":", ",,,", "0x1:0x0,0x2:0x0,0x3:0x0,0x4:0x0,0x5:0x0,0x6:0x0,0x7:0x0,0x8:0x0,0x9:0x0",
                          "-0x1c52e8", "3", "0"};
    for (int it = 0; it < 200000; it++) {
        std::string txt;
        int lines = rng() % 12;
        for (int l = 0; l < lines; l++) {
            if (rng() % 10 == 0) { for (int k = rng() % 40; k > 0; k--) txt += (char) (rng() % 256); txt += '\n'; continue; }
            txt += keys[rng() % 12]; if (rng() % 8) txt += '='; txt += vals[rng() % 17]; txt += (rng() % 2 ? "\n" : "\r\n");
        }
        std::vector<char> buf(txt.begin(), txt.end()); buf.push_back(0);
        Settings s; ParseSettings(buf.data(), s);
        bool ok = s.scale >= 0.7f && s.scale <= 2.5f && s.moneyN >= 0 && s.moneyN <= 8 &&
                  (s.winW == 0 || (s.winW >= 200 && s.winW <= 8000)) && !std::isnan(s.winW) && !std::isnan(s.winH) &&
                  s.nameShift >= -70 && s.nameShift <= 70 && !(s.nameStride & 1);
        for (int i = 0; i < s.moneyN; i++) ok = ok && s.moneyRegOff[i] + 4 <= s.moneyRegSize[i];
        if (!ok) { gFail++; printf("  FAIL settings invariant broken for input:\n%s\n", txt.c_str()); break; }
        // round trip
        char out[1024]; int n = FormatSettings(s, out, sizeof out);
        if (n <= 0 || n >= (int) sizeof out) { gFail++; printf("  FAIL format size %d\n", n); break; }
        Settings s2; ParseSettings(out, s2);
        if (s2.moneyN != s.moneyN || s2.nameStride != s.nameStride || s2.nameOff != s.nameOff ||
            s2.nameShift != s.nameShift || s2.retry != s.retry || s2.interrupt != s.interrupt) { gFail++; printf("  FAIL round trip\n"); break; }
    }
}

int main() {
    printf("name scan (30 random memory layouts)...\n");
    for (int i = 0; i < 30; i++) TestNameScan(i, false);
    printf("name scan with a region unmapped mid-scan (10)...\n");
    for (int i = 100; i < 110; i++) TestNameScan(i, true);
    printf("money find/refine/set/restore (30)...\n");
    for (int i = 0; i < 30; i++) TestMoney(i, false);
    printf("money with a region unmapped mid-refine (10)...\n");
    for (int i = 100; i < 110; i++) TestMoney(i, true);
    printf("money result-list overflow...\n");
    TestMoneyTruncation();
    printf("logger: 4 writer threads + reader/flusher...\n");
    TestLoggerThreads();
    printf("settings parser fuzz (200k inputs)...\n");
    TestSettingsFuzz();
    printf(gFail ? "\n%d FAILURES\n" : "\nALL PASSED\n", gFail);
    return gFail ? 1 : 0;
}
