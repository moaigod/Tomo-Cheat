#pragma once
// Cheat-finder style search for the island's money (stored as cents, u32).
#include "types.h"

namespace moneyscan {
    extern bool gAnyCents;        // game shows whole amounts: match any cents value
    void Start(u32 cents);        // first scan of all writable memory (runs in chunks)
    void Step();                  // call each frame while the menu is open
    bool Running();
    float Progress();

    void Refine(u32 cents);       // keep only addresses that now hold this value
    void Reset();

    int  Count();                 // matches so far (-1 = no scan yet)
    bool Truncated();             // more matches than we could store
    uintptr_t Address(int i);

    // Writes the value to every remaining match (refused if there are too many).
    constexpr int kMaxWrite = 8;
    bool SetAll(u32 cents);

    // "Found": at most kMaxWrite matches left after at least one refine (they are copies of the money).
    bool Has();
    bool Read(u32 *cents);        // value at the first match

    // Saving / restoring all matches as (region size, offset in region) pairs.
    int  Locations(size_t *regSizes, uintptr_t *regOffs, int max);
    int  Restore(const size_t *regSizes, const uintptr_t *regOffs, int n);
}
