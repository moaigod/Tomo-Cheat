# Research notes

Everything below is for **Tomodachi Life: Living the Dream** (title `010051F0207B2000`), main module
build ID `56bf85bd535413464cb75bb6c2683b6711e0bc0b`. Offsets are relative to the start of `main`.
A different game version will have different offsets; the mod checks code signatures before using any.

No game files are in this repository. To follow along you need your own dump of the game's ExeFS
(`main`), decompressed with `tools/nso2bin.py`.

## Tools

| Script | What it does |
|---|---|
| `nso2bin.py main main.bin` | Decompresses an NSO into a flat image (base 0) |
| `nsosyms.py <nso> [filter]` | Lists exported dynamic symbols (what a mod can link against) |
| `xrefidx.py main.bin xrefs.npz` | Builds an ADRP+ADD/LDR cross-reference index |
| `q.py str/x/xs/fn ...` | String lookup, xrefs to an address/string, function-start guess |
| `fnstrs.py <addr> [len]` | Strings referenced in a code range |
| `callers.py <addr>...` | Direct BL/B callers |
| `findconst.py main.bin <hex>...` | Finds MOVZ/MOVK-built 32-bit constants and raw data copies |
| `dis.sh <addr> [n]` | Disassembles with radare2 |

Set `LTD_MAIN` / `LTD_XREFS` if `main.bin` / `xrefs.npz` aren't in the current folder.
`findconst.py` and the xref tools assume this build's `.text` end (`0x025ce6a0`).

## Engine

Same family as Tears of the Kingdom: data-driven AI node graphs, game-data manager (`GameDataMgr`,
`gmd::SaveDataMgr`), hashed names (MurmurHash3, seed 0 — e.g. `"Player"` = `0x08B37691`).
Mii save data is kept in C++ structures at runtime; only ~18 of 5,910 save keys appear as constants
in the code, so editing save keys live isn't the way in.

## Troubles (thought bubbles)

| Offset | Meaning |
|---|---|
| `0x1755a5c` | **RequestTrouble**(component, u32 troubleHash, const s32* target0, const s32* target1, const u64* extra). Writes a request into the Mii's AI blackboard (key `0xac2932f8`); the AI acts on it when the Mii is free. This is the path that shows the bubble. |
| `0x82e4b8` | **GenerateTrouble**(component, const GenParams*) → bool. The real generator. Calling it directly sets the trouble but the bubble is not presented (AI is skipped). |
| `0x1755394` | **HasTrouble**(component) → bool (`id` valid and `+0x190 == 0`) |
| `0x8c1d68` | **ClearTrouble**(component). Hides the bubble at once; the record's id resets a few frames later. |
| `0x17553c4` | Game's own "try generate this id" wrapper around GenerateTrouble |

GenParams (0x20 bytes): `+0 id, +4 target0, +8 target1, +0xc, +0x10 (invalid), +0x18 u64 extra (0)`.
"Invalid" Mii index is the u32 at `0x3882360` (= -1). Zero extra at `0x29f69f8`.

Trouble component record: `+0x38` trouble hash (`0` / `0xb6eede09` = none), `+0x3c..+0x48` targets.
`TroubleSystem` singleton at `0x38c6da0` (size `0x1fc8`, vtable `0x30f0800`).

### Getting a Mii's trouble component
```
mgr      = *(MiiMgr**)(main + 0x38ca0d8)
arr      = *(void**)(mgr + 0x19a8d8)
miiObj   = *(void**)(arr + 0x28 + slot*8)          // slot 0..69, null = empty
handle   = miiObj + 0x400                          // {u32 serial, s32 index}
table    = *(void**)(main + 0x396c778)             // {u32 count; ...; Entry* at +8}, Entry = 16 bytes
actor    = table->entries[index].actor  (if entries[index].serial == serial)
comp     = actor + 0x80 + *(s32*)(actor + 0x80)
```

### Cooldowns
Each trouble has a post-resolution cooldown (`NextTimeMinute`: 0–720 min; 12 h for confessions and
proposals, 45 min for one-sided love) and an auto-expire time. Each Mii also has a "next check" time
that acts as a general cooldown. Many relation troubles also need a story unlock
(e.g. one-sided love needs the `ListenFirstDressUp` introduction) and a valid love target.

## Stays (Mii busy using something)

| Offset | Meaning |
|---|---|
| `0x7dfb24` | **StartStay**(record, miiObj, const Handle* target, const u64* extra). `record+0` = miiObj, `+0x10` target handle. |
| `0x6ca2d8` | **CancelStay**(record): sends `CancelStay` (message `0x50`) to the stay target with the Mii's handle. Every game caller then clears the owner's flag at `record+0x38`. |

Using-right sessions (`actor::usingright::*SessionEvent`) and typed actor events are posted through
small functor objects into per-actor event maps (`0x1d3bacc` / `0xa9b70`).

## Names
Mii names live outside the Mii manager as UTF-16 (WString32, stride 0x40). The mod finds the list by
scanning memory and scoring candidates (count ≈ number of Miis, stride 0x40, letters, distinct entries,
rejecting pointer- and float-shaped junk), then remembers its location.

## Money
Island money is a u32 in cents (max 999,999.99, save key `Player.Money` = `0x365FAB1F`). It's kept in
several copies (7 in testing) that change together; the mod finds them with a find/refine search.
