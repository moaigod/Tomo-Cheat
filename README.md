# Tomo-Cheat — LTD Trouble Menu

An in-game menu mod for **Tomodachi Life: Living the Dream** (Switch), made for the **Eden** emulator.
Open it with **hold ZL + press ZR**.

- **Give bubble** — pick a Mii, one of 115 troubles (thought bubbles) and a target Mii. The mod hands
  the request to the game's own trouble system, so the bubble behaves like a natural one. If the Mii
  is busy using something it can stop that first, and it keeps retrying until the Mii is at home.
- **Money** — find your money once (find → refine), then set it or add to it. The location is remembered.
- **Names** — Mii names are found automatically and remembered.
- **Log / snapshot** — everything is also written to the emulated SD card so you can copy it.
- **Settings** — UI scale, window size, behaviour toggles.

> Built for game build ID `56bf85bd535413464cb75bb6c2683b6711e0bc0b` only. The mod checks the game's code
> at startup and switches its game features off (instead of crashing) on any other version.

## Install (Eden)

1. Download `LTD-Trouble-Menu.zip` from `release/` (or build it, below).
2. In Eden, right-click the game → **Open Mod Data Location**.
3. Copy the `LTD Trouble Menu` folder there, so you have
   `load/010051F0207B2000/LTD Trouble Menu/exefs/subsdk9`.
4. Right-click the game → **Properties → Add-Ons** and make sure it's ticked.
5. **Back up your save.**

Files the mod writes go to Eden's emulated SD card: `<Eden data folder>/sdmc/LTDTroubleMenu/`
(`log.txt`, `state.txt` from *Log → Save snapshot*, `settings.txt`).

## Good to know

- Troubles only show while the Mii is at home, and the game's own rules still apply: cooldowns
  (up to 12 hours for confessions/proposals), story unlocks, and relationship conditions.
  A red "refused" in the menu usually means one of those.
- Stopping a busy Mii only works for activities the game runs as a "stay" (and that started after the
  game loaded with the mod).

## Build

Needs a Linux shell (WSL works) with a stock aarch64 cross compiler — no devkitPro:

```sh
sudo apt install g++-aarch64-linux-gnu liblz4-dev python3 zip
cd mod
make            # -> build/subsdk9
make package    # -> build/LTD-Trouble-Menu.zip
```

The committed trouble list has names only. To also show each trouble's sentence in the menu, get
`static/troubles.json` from the [LTD Save Editor](https://github.com/alexislours/ltd-save-editor) and run
`python3 tools/gen_troubles.py path/to/troubles.json --with-text` before `make`.

### Tests

`test/` runs the real scanner, logger and settings code on your PC against a fake memory map with
AddressSanitizer/UBSan (plus a ThreadSanitizer run):

```sh
cd test && make test && make tsan
```

## How it works

See [`research/NOTES.md`](research/NOTES.md) for the reverse-engineering notes (offsets, structures,
call paths) and the scripts used to find them.

## Credits

- [exlaunch](https://github.com/shadowninja108/exlaunch) — module loader / hooking (GPL-2.0)
- [SMO-Exlaunch-Base](https://github.com/CraftyBoss/SMO-Exlaunch-Base) — ImGui NVN backend, input helper, SDK headers (GPL-2.0)
- [Dear ImGui](https://github.com/ocornut/imgui) (MIT)
- [switch-tools](https://github.com/switchbrew/switch-tools) — `elf2nso` (ISC)
- [LTD Save Editor](https://github.com/alexislours/ltd-save-editor) — trouble list and save-format knowledge
- [tlmodding](https://github.com/tlmodding) — community research

## License

GPL-2.0 (see `LICENSE`), because it's built on exlaunch and SMO-Exlaunch-Base. Bundled third-party code
keeps its own license (`mod/imgui/LICENSE.txt`, `mod/tools/elf2nso/COPYING`).

Not affiliated with or endorsed by Nintendo. You need your own copy of the game.
