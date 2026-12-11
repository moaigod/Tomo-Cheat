#include "ltd.hpp"
#include "namescan.hpp"
#include "lib.hpp"
#include "logger/Logger.hpp"
#include "nx/kernel/svc.h"
#include <string.h>
#include <stdio.h>

namespace nn::os { struct ThreadType; ThreadType *GetCurrentThread(); }

namespace ltd {

    // ---- Offsets (main module) -------------------------------------------------------------
    namespace off {
        constexpr uintptr_t RequestTrouble   = 0x1755a5c; // (comp, u32 id, const s32* tgt0, const s32* tgt1, const u64* extra)
        constexpr uintptr_t HasTrouble       = 0x1755394; // bool (comp)
        constexpr uintptr_t ClearTrouble     = 0x8c1d68;  // void (comp)
        constexpr uintptr_t GenerateTrouble  = 0x82e4b8;  // bool (comp, const GenParams*)  - real generator
        constexpr uintptr_t MiiMgrInstance   = 0x38ca0d8; // MiiMgr*  ; array ptr at +0x19a8d8
        constexpr uintptr_t MiiArrayField    = 0x19a8d8;
        constexpr uintptr_t ActorTable       = 0x396c778; // {u32 count; ...; Entry* at +8}, Entry = 16 bytes
        constexpr uintptr_t InvalidMiiIndex  = 0x3882360; // u32 global used for "no second target"
        constexpr uintptr_t ZeroExtra        = 0x29f69f8; // 8 zero bytes the game passes as "extra"
        constexpr uintptr_t StartStay        = 0x7dfb24;  // void (StayRecord*, MiiObj*, const Handle* target, const u64* extra)
        constexpr uintptr_t CancelStay       = 0x6ca2d8;  // void (StayRecord*) - game's own "stop this stay"
    }

    using RequestTroubleFn = void (*)(void *, u32, const s32 *, const s32 *, const u64 *);
    using HasTroubleFn     = bool (*)(void *);
    using ClearTroubleFn   = void (*)(void *);

    // Parameter block the game builds for its generator (see 0x17553c4 / 0x1755f44).
    struct GenParams {
        u32 id;        // +0x00 trouble hash
        s32 target0;   // +0x04
        s32 target1;   // +0x08
        s32 unk0c;     // +0x0c (invalid)
        s32 unk10;     // +0x10 (invalid)
        u32 pad14;
        u64 extra;     // +0x18 (0)
    };
    static_assert(sizeof(GenParams) == 0x20);
    using GenerateTroubleFn = bool (*)(void *, const GenParams *);

    static uintptr_t Base(uintptr_t o) { return exl::util::modules::GetTargetOffset(o); }

    bool gGameOk = false;   // set by VerifyGame(); every game access is skipped when false

    // First 16 bytes of each game function we call or hook, from build 56bf85bd...
    struct Sig { uintptr_t off; u8 bytes[16]; };
    static const Sig kSigs[] = {
        {off::RequestTrouble,  {0xff,0x03,0x02,0xd1,0xfd,0x7b,0x06,0xa9,0xf3,0x3b,0x00,0xf9,0xfd,0x83,0x01,0x91}},
        {off::HasTrouble,      {0x08,0x38,0x40,0xb9,0x29,0xc1,0x9b,0x52,0xc9,0xdd,0xb6,0x72,0x1f,0x01,0x00,0x71}},
        {off::ClearTrouble,    {0x01,0x38,0x40,0xb9,0x28,0xc1,0x9b,0x52,0xc8,0xdd,0xb6,0x72,0x3f,0x00,0x08,0x6b}},
        {off::GenerateTrouble, {0xff,0xc3,0x07,0xd1,0xfd,0x7b,0x19,0xa9,0xfc,0x6f,0x1a,0xa9,0xfa,0x67,0x1b,0xa9}},
        {off::StartStay,       {0xff,0x83,0x02,0xd1,0xfd,0x7b,0x06,0xa9,0xf7,0x3b,0x00,0xf9,0xf6,0x57,0x08,0xa9}},
        {off::CancelStay,      {0xfd,0x7b,0xbe,0xa9,0xf3,0x0b,0x00,0xf9,0xfd,0x03,0x00,0x91,0xf3,0x03,0x00,0xaa}},
    };

    bool VerifyGame() {
        gGameOk = true;
        for (auto &sg : kSigs) {
            const u8 *p = (const u8 *) exl::util::modules::GetTargetOffset(sg.off);
            if (!IsReadable(p, 16) || memcmp(p, sg.bytes, 16) != 0) {
                gGameOk = false;
                Logger::log("Game version check FAILED at +%lx - trouble features disabled\n", (unsigned long) sg.off);
                break;
            }
        }
        if (gGameOk) Logger::log("Game version check OK\n");
        return gGameOk;
    }

    bool IsScannableType(u32 type) {
        switch (type & 0xFF) {
            case 0x02: case 0x04: case 0x05: case 0x07: case 0x09: case 0x0B: return true;  // normal/data/heap/mapped
            default: return false;   // IO, shared/transfer memory, IPC buffers, stacks, code
        }
    }

    int  gNameOffset = -1;   // (build 1 leftover, unused for names now)
    bool gRunOnAnyThread = false;
    bool gUseDirectGenerate = false;
    bool gForceClearField = false;
    bool gWriteTarget = true;
    u32  gFrame = 0;
    u32  gTickCount = 0;
    static nn::os::ThreadType *sGameThread = nullptr;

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

    template <typename T>
    static bool Read(uintptr_t addr, T *out) {
        if (!IsReadable((void *) addr, sizeof(T))) return false;
        *out = *(const T *) addr;
        return true;
    }

    void *GetMiiMgr() {
        if (!gGameOk) return nullptr;
        uintptr_t mgr;
        if (!Read(Base(off::MiiMgrInstance), &mgr) || !mgr) return nullptr;
        return (void *) mgr;
    }

    void *GetMiiObject(int idx) {
        if (idx < 0 || idx >= kMaxMii) return nullptr;
        uintptr_t mgr = (uintptr_t) GetMiiMgr();
        if (!mgr) return nullptr;
        uintptr_t arr;
        if (!Read(mgr + off::MiiArrayField, &arr) || !arr) return nullptr;
        uintptr_t obj;
        if (!Read(arr + (uintptr_t) idx * 8 + 0x28, &obj) || !obj) return nullptr;
        if (!IsReadable((void *) obj, 0x408)) return nullptr;
        return (void *) obj;
    }

    void *GetTroubleComponent(int idx) {
        auto obj = (uintptr_t) GetMiiObject(idx);
        if (!obj) return nullptr;
        u32 serial = *(u32 *) (obj + 0x400);
        s32 slot   = *(s32 *) (obj + 0x404);
        if (slot < 0) return nullptr;

        uintptr_t table;
        if (!Read(Base(off::ActorTable), &table) || !table) return nullptr;
        u32 count; uintptr_t entries;
        if (!Read(table, &count) || !Read(table + 8, &entries) || !entries) return nullptr;
        if ((u32) slot >= count) return nullptr;
        uintptr_t e = entries + (uintptr_t) slot * 16;
        u32 eSerial; uintptr_t actor;
        if (!Read(e + 4, &eSerial) || eSerial != serial) return nullptr;
        if (!Read(e + 8, &actor) || !actor) return nullptr;

        s32 compOff;
        if (!Read(actor + 0x80, &compOff) || compOff == 0) return nullptr;
        uintptr_t comp = actor + 0x80 + (intptr_t) compOff;
        if (!IsReadable((void *) comp, 0x198)) return nullptr;
        return (void *) comp;
    }

    bool ReadCurrentTrouble(void *comp, u32 *out) {
        return comp && Read((uintptr_t) comp + 0x38, out);
    }

    // ---- Names ---------------------------------------------------------------------------
    static size_t Utf16ToUtf8(const u16 *src, size_t maxChars, char *out, size_t outSize) {
        size_t o = 0;
        for (size_t i = 0; i < maxChars && src[i]; i++) {
            u32 c = src[i];
            if (c >= 0xD800 && c <= 0xDFFF) c = '?';
            char buf[3]; size_t n;
            if (c < 0x80) { buf[0] = (char) c; n = 1; }
            else if (c < 0x800) { buf[0] = 0xC0 | (c >> 6); buf[1] = 0x80 | (c & 0x3F); n = 2; }
            else { buf[0] = 0xE0 | (c >> 12); buf[1] = 0x80 | ((c >> 6) & 0x3F); buf[2] = 0x80 | (c & 0x3F); n = 3; }
            if (o + n + 1 > outSize) break;
            memcpy(out + o, buf, n); o += n;
        }
        out[o] = 0;
        return o;
    }

    // A plausible name: 1..31 UTF-16 units, null-terminated, printable, preceded by a 0 unit.
    static int PlausibleString(const u16 *p, int maxUnits) {
        int n = 0;
        while (n < maxUnits && p[n]) {
            u16 c = p[n];
            if (c < 0x20 || (c >= 0x7F && c < 0xA0) || (c >= 0xD800 && c <= 0xDFFF) || c >= 0xFFF0) return 0;
            n++;
        }
        if (n == 0 || n >= maxUnits) return 0;
        return n;
    }

    static constexpr int kScanSize = 0x1000;

    void ScanMiiStrings(int idx, void (*cb)(int, const char *, void *), void *user) {
        auto obj = (uintptr_t) GetMiiObject(idx);
        if (!obj) return;
        size_t size = IsReadable((void *) obj, kScanSize) ? kScanSize : 0x408;
        const u16 *w = (const u16 *) obj;
        size_t units = size / 2;
        for (size_t i = 1; i + 2 < units; i++) {
            if (w[i - 1] != 0) continue;
            int n = PlausibleString(w + i, (int) (units - i < 32 ? units - i : 32));
            if (n >= 2) {
                char u8[100];
                Utf16ToUtf8(w + i, n, u8, sizeof(u8));
                cb((int) (i * 2), u8, user);
                i += n;
            }
        }
    }

    int gNameShift = 0;

    bool GetMiiName(int idx, char *out, size_t outSize) {
        out[0] = 0;
        int slot = idx + gNameShift;
        if (slot < 0) return false;
        return namescan::ReadName(slot, out, outSize);
    }

    // ---- Request queue (runs on game thread) -----------------------------------------------
    static HasTroubleFn sHasTroubleOrig = nullptr;
    static GenerateTroubleFn sGenOrig = nullptr;   // un-hooked generator (set in InstallHooks)
    static void MonitorAll();
    static nn::os::ThreadType *sLogicThread = nullptr;
    u32 gLogicTicks = 0;

    // ---- Stay tracking ("busy" = sitting / lying / using something, started through StartStay) ----
    // A stay record's first field is the Mii object; the owner's "staying" flag is record+0x38
    // (every game caller does: CancelStay(owner+0x40); owner+0x78 = 0).
    bool gInterruptBusy = true;
    static uintptr_t sStay[kMaxMii];          // active stay record per Mii slot (0 = none known)
    static u32 sStayStartFrame[kMaxMii];
    using CancelStayFn = void (*)(void *);
    static CancelStayFn sCancelStayOrig = nullptr;

    static int SlotOfMiiObject(uintptr_t miiObj) {
        if (!miiObj) return -1;
        for (int i = 0; i < kMaxMii; i++) if ((uintptr_t) GetMiiObject(i) == miiObj) return i;
        return -1;
    }

    bool IsBusy(int mii, int *seconds) {
        if (mii < 0 || mii >= kMaxMii || !sStay[mii]) return false;
        uintptr_t rec = sStay[mii];
        if (!IsReadable((void *) rec, 0x40)) { sStay[mii] = 0; return false; }
        if (*(uintptr_t *) rec != (uintptr_t) GetMiiObject(mii) || *(u8 *) (rec + 0x38) == 0) return false;
        if (seconds) *seconds = (int) ((gFrame - sStayStartFrame[mii]) / 60);
        return true;
    }

    // Game thread only. Returns true if a stay was cancelled.
    static bool InterruptStay(int mii) {
        if (!IsBusy(mii, nullptr) || !sCancelStayOrig) return false;
        uintptr_t rec = sStay[mii];
        Logger::log("Mii %d: interrupting current activity (stay record %p)\n", mii, (void *) rec);
        sStay[mii] = 0;                 // forget first: the game code below may call back into our hooks
        sCancelStayOrig((void *) rec);
        *(u8 *) (rec + 0x38) = 0;
        return true;
    }

    static int sCheckMii = -1, sCheckTarget = -1;
    static u32 sCheckHash = 0, sCheckStart = 0, sRetryStart = 0;
    enum class Stage { Idle, Start, AfterInterrupt, WaitClear, Generate };
    struct Pending { bool active; int mii; u32 hash; int target; };
    static Pending sPending{};
    static Stage sStage = Stage::Idle;
    static u32 sWaitStart = 0;

    static bool IsNone(u32 id) { return id == 0 || id == 0xb6eede09u; }

    bool QueueGiveTrouble(int mii, u32 hash, int target) {
        if (!gGameOk) { Logger::log("Unsupported game version - request ignored\n"); return false; }
        if (sPending.active) { Logger::log("Busy: previous request not finished yet\n"); return false; }
        sCheckMii = -1;   // a new request replaces any one still waiting
        sPending = {false, mii, hash, target};
        sStage = Stage::Start;
        __atomic_store_n(&sPending.active, true, __ATOMIC_RELEASE);
        Logger::log("Queued: Mii %d trouble %08x target %d\n", mii, hash, target);
        return true;
    }

    static void Finish() {
        sStage = Stage::Idle;
        __atomic_store_n(&sPending.active, false, __ATOMIC_RELEASE);
    }

    static void LogState(const char *tag, void *comp) {
        auto c = (uintptr_t) comp;
        Logger::log("  %s: id=%08x t=%d,%d f190=%x f194=%x f9c=%x\n", tag, *(u32 *) (c + 0x38),
                    *(s32 *) (c + 0x3c), *(s32 *) (c + 0x40), *(u32 *) (c + 0x190), *(u32 *) (c + 0x194),
                    *(u32 *) (c + 0x9c));
    }

    // Watch a Mii for ~60s after a generate and log every change of its trouble record.
    static int sWatchMii = -1;
    static u32 sWatchStart = 0;
    static u32 sWatchLast[6];

    static void StartWatch(int mii) {
        sWatchMii = mii;
        sWatchStart = gFrame;
        memset(sWatchLast, 0xAA, sizeof(sWatchLast));
    }

    static void Watch() {
        if (sWatchMii < 0) return;
        if (gFrame - sWatchStart > 3600) {
            Logger::log("watch Mii %d: stopped after 60s\n", sWatchMii);
            sWatchMii = -1;
            return;
        }
        void *comp = GetTroubleComponent(sWatchMii);
        if (!comp) return;
        auto c = (uintptr_t) comp;
        u32 now[6] = {*(u32 *) (c + 0x38), *(u32 *) (c + 0x3c), *(u32 *) (c + 0x40),
                      *(u32 *) (c + 0x190), *(u32 *) (c + 0x194), *(u32 *) (c + 0x9c)};
        if (memcmp(now, sWatchLast, sizeof(now)) != 0) {
            Logger::log("watch +%.1fs: id=%08x t=%d,%d f190=%x f194=%x f9c=%x\n",
                        (gFrame - sWatchStart) / 60.0f, now[0], (s32) now[1], (s32) now[2], now[3], now[4], now[5]);
            memcpy(sWatchLast, now, sizeof(now));
        }
    }

    // Result of the last request, shown in the menu.
    char gResult[160] = "";
    int  gResultState = 0;   // 0 none, 1 waiting, 2 ok, 3 refused
    bool gRetryUntilHome = true;
    int  gRetrySeconds = 0;  // seconds spent retrying (for the UI)
    static constexpr u32 kAttemptFrames = 300;        // 5 s per attempt
    static constexpr u32 kRetryLimitFrames = 60 * 600; // give up after 10 min

    static void SendRequest(void *comp, int target, u32 hash) {
        s32 inv = *(s32 *) Base(off::InvalidMiiIndex);
        s32 t0 = target >= 0 ? target : inv;
        s32 t1 = inv;
        auto req = (RequestTroubleFn) Base(off::RequestTrouble);
        req(comp, hash, &t0, &t1, (const u64 *) Base(off::ZeroExtra));
    }

    void CancelRequest() {
        if (sCheckMii >= 0) Logger::log("Mii %d: request cancelled\n", sCheckMii);
        sCheckMii = -1;
        gResultState = 3;
        snprintf(gResult, sizeof(gResult), "Cancelled.");
    }

    bool IsWaiting() { return sCheckMii >= 0; }

    static bool sInCheck = false;
    static void CheckResultImpl();
    static void CheckResult() {
        if (sInCheck || sCheckMii < 0) return;
        sInCheck = true;
        CheckResultImpl();
        sInCheck = false;
    }

    static void CheckResultImpl() {
        if (sCheckMii < 0) return;
        void *comp = GetTroubleComponent(sCheckMii);
        u32 id = comp ? *(u32 *) ((uintptr_t) comp + 0x38) : 0;
        gRetrySeconds = (int) ((gFrame - sRetryStart) / 60);
        if (id == sCheckHash) {
            snprintf(gResult, sizeof(gResult), "Bubble given! (took %ds)", gRetrySeconds);
            gResultState = 2;
            Logger::log("Mii %d: trouble %08x accepted after %ds\n", sCheckMii, sCheckHash, gRetrySeconds);
            sCheckMii = -1;
            return;
        }
        if (gFrame - sCheckStart < kAttemptFrames) return;

        if (!IsNone(id)) {
            snprintf(gResult, sizeof(gResult), "Stopped: the Mii got a different trouble (%08x) meanwhile.", id);
            gResultState = 3;
            Logger::log("Mii %d: got %08x while waiting, stopping\n", sCheckMii, id);
            sCheckMii = -1;
            return;
        }
        if (!gRetryUntilHome || gFrame - sRetryStart > kRetryLimitFrames || !comp) {
            snprintf(gResult, sizeof(gResult),
                     gRetryUntilHome ? "Gave up after 10 minutes - that trouble's conditions aren't met."
                                     : "Not taken. The Mii must be at home, and some troubles need special conditions.");
            gResultState = 3;
            Logger::log("Mii %d: trouble %08x not taken\n", sCheckMii, sCheckHash);
            sCheckMii = -1;
            return;
        }
        // resend and keep waiting (stop whatever the Mii started doing in the meantime)
        if (gInterruptBusy) InterruptStay(sCheckMii);
        SendRequest(comp, sCheckTarget, sCheckHash);
        sCheckStart = gFrame;
        gResultState = 1;
        snprintf(gResult, sizeof(gResult),
                 "Waiting - the Mii needs to be at home. Retrying every 5s (%ds so far)...", gRetrySeconds);
    }

    static void DoGenerate(void *comp) {
        const Pending &p = sPending;
        s32 inv = *(s32 *) Base(off::InvalidMiiIndex);
        LogState("before", comp);
        if (gUseDirectGenerate) {
            GenParams gp{};
            gp.id = p.hash;
            gp.target0 = p.target >= 0 ? p.target : inv;
            gp.target1 = inv; gp.unk0c = inv; gp.unk10 = inv; gp.extra = 0;
            auto gen = sGenOrig ? sGenOrig : (GenerateTroubleFn) Base(off::GenerateTrouble);
            bool ok = gen(comp, &gp);
            Logger::log("Mii %d: generate %08x -> %s\n", p.mii, p.hash, ok ? "OK" : "REFUSED");
            gResultState = ok ? 2 : 3;
            snprintf(gResult, sizeof(gResult), ok ? "Generated directly (debug mode - no bubble animation)." : "Refused.");
            if (ok && p.target >= 0 && gWriteTarget) {
                *(s32 *) ((uintptr_t) comp + 0x3c) = p.target;
                Logger::log("  wrote target %d into record\n", p.target);
            }
            if (ok && gMonitor) StartWatch(p.mii);
        } else {
            SendRequest(comp, p.target, p.hash);
            Logger::log("Mii %d: request message sent for %08x\n", p.mii, p.hash);
            sCheckMii = p.mii; sCheckHash = p.hash; sCheckTarget = p.target;
            sCheckStart = gFrame; sRetryStart = gFrame;
            gResultState = 1;
            snprintf(gResult, sizeof(gResult), "Sent - waiting for the Mii to react...");
        }
        LogState("after", comp);
    }

    static bool sInProcess = false;
    static void ProcessQueueImpl();

    static void ProcessQueue() {
        if (sInProcess || !__atomic_load_n(&sPending.active, __ATOMIC_ACQUIRE)) return;
        sInProcess = true;          // game code we call may hit our HasTrouble hook again
        ProcessQueueImpl();
        sInProcess = false;
    }

    static void ProcessQueueImpl() {
        void *comp = GetTroubleComponent(sPending.mii);
        if (!comp) {
            Logger::log("Mii %d: no trouble component (slot empty or not loaded)\n", sPending.mii);
            Finish();
            return;
        }
        auto has   = sHasTroubleOrig ? sHasTroubleOrig : (HasTroubleFn) Base(off::HasTrouble);
        auto clear = (ClearTroubleFn) Base(off::ClearTrouble);
        u32 cur = *(u32 *) ((uintptr_t) comp + 0x38);

        switch (sStage) {
            case Stage::Start:
                if (gInterruptBusy && InterruptStay(sPending.mii)) {
                    sWaitStart = gFrame;
                    sStage = Stage::AfterInterrupt;   // give the AI a moment to stand up
                    return;
                }
                [[fallthrough]];
            case Stage::AfterInterrupt:
                if (sStage == Stage::AfterInterrupt && gFrame - sWaitStart < 20) return;
                if (!IsNone(cur)) {
                    Logger::log("Mii %d: has %08x (active=%d), clearing\n", sPending.mii, cur, (int) has(comp));
                    clear(comp);
                    sWaitStart = gFrame;
                    sStage = Stage::WaitClear;
                    return;
                }
                DoGenerate(comp);
                Finish();
                return;
            case Stage::Generate:
                DoGenerate(comp);
                Finish();
                return;
            case Stage::WaitClear:
                if (IsNone(cur)) {
                    Logger::log("Mii %d: cleared after %u frames\n", sPending.mii, gFrame - sWaitStart);
                    sStage = Stage::Generate;   // generate on the next tick
                    return;
                }
                if (gFrame - sWaitStart > 300) {
                    if (gForceClearField) {
                        Logger::log("Mii %d: still %08x, forcing field to none\n", sPending.mii, cur);
                        *(u32 *) ((uintptr_t) comp + 0x38) = 0xb6eede09u;
                        sStage = Stage::Generate;
                    } else {
                        Logger::log("Mii %d: trouble %08x did not clear in 5s, giving up\n", sPending.mii, cur);
                        gResultState = 3;
                        snprintf(gResult, sizeof(gResult), "Couldn't clear this Mii's current bubble. Try again in a moment.");
                        Finish();
                    }
                }
                return;
            default:
                Finish();
                return;
        }
    }

    void SetGameThread() { sGameThread = nn::os::GetCurrentThread(); }

    // Input-poll hook: runs on whatever thread polls the controller.
    void Tick() {
        auto cur = nn::os::GetCurrentThread();
        bool onGame = cur == sGameThread || (sLogicThread && cur == sLogicThread);
        if (onGame) gTickCount++;
        if (!onGame && !gRunOnAnyThread) return;
        Watch();
        MonitorAll();
        CheckResult();
        ProcessQueue();
    }

    // Hook on the game's own TroubleSystem "has trouble" check: always the game-logic thread.
    HOOK_DEFINE_TRAMPOLINE(HasTroubleHook) {
        static bool Callback(void *comp) {
            sLogicThread = nn::os::GetCurrentThread();
            gLogicTicks++;
            if (!sInProcess) { Watch(); MonitorAll(); CheckResult(); }
            ProcessQueue();
            return Orig(comp);
        }
    };

    // ---- Monitor: log natural trouble activity ---------------------------------------------
    bool gMonitor = false;
    static u32 sMon[kMaxMii][4];
    static bool sMonInit = false;
    static u32 sMonFrame = 0;

    static void MonitorAll() {
        if (!gMonitor || gFrame - sMonFrame < 20) return;
        sMonFrame = gFrame;
        for (int i = 0; i < kMaxMii; i++) {
            void *comp = GetTroubleComponent(i);
            u32 now[4] = {0, 0, 0, 0};
            if (comp) {
                auto c = (uintptr_t) comp;
                now[0] = *(u32 *) (c + 0x38); now[1] = *(u32 *) (c + 0x3c);
                now[2] = *(u32 *) (c + 0x190); now[3] = *(u32 *) (c + 0x194);
            }
            if (sMonInit && memcmp(now, sMon[i], sizeof(now)) != 0)
                Logger::log("[%.0fs] Mii %d: id %08x->%08x t=%d f190 %x->%x f194 %x->%x\n", gFrame / 60.0f, i,
                            sMon[i][0], now[0], (s32) now[1], sMon[i][2], now[2], sMon[i][3], now[3]);
            memcpy(sMon[i], now, sizeof(now));
        }
        sMonInit = true;
    }

    HOOK_DEFINE_TRAMPOLINE(StartStayHook) {
        static void Callback(void *rec, void *miiObj, const void *target, const void *extra) {
            Orig(rec, miiObj, target, extra);
            int slot = SlotOfMiiObject((uintptr_t) miiObj);
            if (slot >= 0) {
                sStay[slot] = (uintptr_t) rec;
                sStayStartFrame[slot] = gFrame;
                if (gMonitor) {
                    uintptr_t lr = (uintptr_t) __builtin_return_address(0) - exl::util::modules::GetTargetStart();
                    Logger::log("[%.0fs] Mii %d started a stay (from +%lx)\n", gFrame / 60.0f, slot, (unsigned long) lr);
                }
            }
        }
    };

    HOOK_DEFINE_TRAMPOLINE(CancelStayHook) {
        static void Callback(void *rec) {
            for (int i = 0; i < kMaxMii; i++)
                if (sStay[i] == (uintptr_t) rec) {
                    sStay[i] = 0;
                    if (gMonitor) Logger::log("[%.0fs] Mii %d stay ended\n", gFrame / 60.0f, i);
                }
            Orig(rec);
        }
    };

    HOOK_DEFINE_TRAMPOLINE(GenerateHook) {
        static bool Callback(void *comp, const GenParams *gp) {
            uintptr_t lr = (uintptr_t) __builtin_return_address(0) - exl::util::modules::GetTargetStart();
            bool ok = Orig(comp, gp);
            if (gMonitor)
                Logger::log("[%.0fs] game generate %08x t=%d from +%lx -> %s (comp %p)\n", gFrame / 60.0f,
                            gp->id, gp->target0, (unsigned long) lr, ok ? "OK" : "no", comp);
            return ok;
        }
    };

    void InstallHooks() {
        if (!VerifyGame()) return;   // never patch code we don't recognise
        GenerateHook::InstallAtOffset(off::GenerateTrouble);
        StartStayHook::InstallAtOffset(off::StartStay);
        CancelStayHook::InstallAtOffset(off::CancelStay);
        sCancelStayOrig = [](void *r) { CancelStayHook::Orig(r); };
        sGenOrig = [](void *c, const GenParams *g) -> bool { return GenerateHook::Orig(c, g); };
        HasTroubleHook::InstallAtOffset(off::HasTrouble);
        sHasTroubleOrig = [](void *c) -> bool { return HasTroubleHook::Orig(c); };
    }
}
