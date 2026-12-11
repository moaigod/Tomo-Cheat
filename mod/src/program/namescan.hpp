#pragma once
// Finds the in-memory table of Mii names: an array of short UTF-16 strings with a constant stride.
#include "types.h"

namespace namescan {

    struct Candidate {
        uintptr_t base;     // address of entry 0
        u32 stride;         // bytes between entries
        int count;          // consecutive plausible entries
        int score;          // how name-list-like it is
        char preview[160];  // first few strings, UTF-8
    };

    enum class Mode { MiiManager, WholeHeap };

    void Start(Mode mode, int expectedCount = 0);
    void Step();            // call once per frame; scans a chunk
    bool Running();
    float Progress();       // 0..1
    int  CandidateCount();
    const Candidate &GetCandidate(int i);

    // The table currently used for names (0 = none).
    extern uintptr_t gTableBase;
    extern u32 gTableStride;
    void Use(const Candidate &c);

    // Read the name for slot i from the chosen table.
    bool ReadName(int slot, char *out, size_t outSize);

    // Does a table at (base, stride) give a plausible name for every one of these slots?
    bool Validate(uintptr_t base, u32 stride, const bool *validSlots, int nSlots, int shift);

    // Location of the current table relative to the memory region it lives in.
    bool RegionLocation(uintptr_t *regionOffset, size_t *regionSize);

    // Restore: try Mii-manager offset, then (region size, offset inside region). Validates before use.
    bool Restore(intptr_t mgrOff, size_t regSize, uintptr_t regOff, u32 stride,
                 const bool *validSlots, int nSlots, int shift);

    // After a scan: pick the most name-like table (stride 0x40 preferred). Returns index or -1.
    int AutoPick();
    extern bool gAutoPicked;

    // Signed offset of the table from the Mii manager (0 if unknown).
    intptr_t TableOffsetFromMiiMgr();
}
