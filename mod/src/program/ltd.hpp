#pragma once
// Tomodachi Life: Living the Dream - game interface for the trouble menu.
// All offsets are relative to the start of the game's main module and are only valid for
// build id 56bf85bd535413464cb75bb6c2683b6711e0bc0b.
#include "types.h"

namespace ltd {

    constexpr int kMaxMii = 70;   // game checks index <= 0x45

    // Returns the Mii's trouble component (what the game passes to its trouble functions), or null.
    void *GetTroubleComponent(int miiIndex);

    void *GetMiiMgr();
    extern int gNameShift;   // name table index = Mii slot + shift

    // Raw per-Mii info object (holds the actor handle at +0x400). Null if the slot is empty.
    void *GetMiiObject(int miiIndex);

    // Current trouble hash on a component (0 / 0xb6eede09 = none). Returns false if unreadable.
    bool ReadCurrentTrouble(void *component, u32 *outHash);

    // Best-effort UTF-8 name for a Mii slot (uses the configured name offset, see below).
    bool GetMiiName(int miiIndex, char *out, size_t outSize);

    // Name lookup configuration: offset of the UTF-16 name inside the Mii object.
    // -1 = auto-detect (first plausible UTF-16 string).
    extern int gNameOffset;

    // Debug: list UTF-16 strings inside a Mii object. Calls cb(offset, utf8) for each.
    void ScanMiiStrings(int miiIndex, void (*cb)(int offset, const char *utf8, void *user), void *user);

    // Queue "give this Mii this trouble" to run on the game thread on the next tick.
    // target = Mii index of the trouble's target, or -1 for none.
    bool QueueGiveTrouble(int miiIndex, u32 troubleHash, int target);

    // Called from the input hook on every game-thread frame.
    void Tick();
    void SetGameThread();           // call once from exl_main (runs on the main thread)
    extern bool gRunOnAnyThread;    // debug fallback: process the queue from whichever thread ticks
    extern u32 gTickCount;          // how many game-thread ticks we've seen (debug)
    extern u32 gLogicTicks;         // calls of the game's HasTrouble (debug)
    void InstallHooks();
    extern bool gUseDirectGenerate; // call the generator directly instead of the AI request
    extern bool gRetryUntilHome;   // keep re-sending until the Mii takes it (it must be at home)
    extern int  gRetrySeconds;
    void CancelRequest();
    bool IsWaiting();
    extern char gResult[160];      // last request result text
    extern int  gResultState;      // 0 none, 1 waiting, 2 ok, 3 refused
    extern bool gMonitor;           // log natural trouble activity for all Miis
    extern bool gWriteTarget;       // write the chosen target into the record after generating
    extern bool gForceClearField;   // if clearing never finishes, overwrite the trouble field
    extern u32  gFrame;             // render frame counter

    bool IsReadable(const void *p, size_t size);
    bool IsScannableType(u32 memType);  // memory types safe and worth scanning
    bool VerifyGame();                  // checks code signatures; false = unsupported version
    extern bool gGameOk;
    extern bool gInterruptBusy;         // stop the Mii's current activity before giving a bubble
    bool IsBusy(int mii, int *seconds); // Mii is in a stay (sitting/lying/using something) we know about
}
