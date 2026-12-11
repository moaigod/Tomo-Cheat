LTD Trouble Menu
Tomodachi Life: Living the Dream (010051F0207B2000)
Built for game build ID 56bf85bd535413464cb75bb6c2683b6711e0bc0b only.
If the game updates, this mod needs updating too. It checks the game's code at startup and
switches its trouble features off (instead of crashing) if the version doesn't match.

INSTALL (Eden)
1. Right-click the game in Eden > Open Mod Data Location.
2. Copy the whole "LTD Trouble Menu" folder in there, so you have:
     .../load/010051F0207B2000/LTD Trouble Menu/exefs/subsdk9
3. Right-click the game > Properties > Add-Ons: make sure "LTD Trouble Menu" is checked.
4. Keep a backup of your save.

USE
- Hold ZL and press ZR to open/close the menu. Game input is paused while it is open.
- Give bubble: pick a Mii, a trouble, a target (if the trouble uses one), "Give bubble".
  If the Mii already has a bubble it is cleared first.
  Troubles only appear while the Mii is at home: the mod keeps retrying every 5 seconds
  (up to 10 minutes) and shows a small "waiting" note on screen until the Mii takes it.
  green = bubble given, red = the game refused it (that trouble's conditions aren't met).
  EXPERIMENTAL: if the Mii is busy (sitting, lying, using something) the mod first stops
  that activity the same way the game does. Toggle in Settings. Not every activity can be
  stopped this way - turn on Debug > Monitor to see which ones show "started a stay".
- Names: picked automatically the first time. If they look wrong, Names tab > click the
  right list. Your choice is remembered.
- Money tab: find your money once (type your current amount > Find, spend/earn a bit,
  type the new amount > Refine; a few matches that never go away are copies of your money). Then Set / +1,000 / Max. The location is
  remembered. Use the +/- digit dial with a controller.
- Settings: UI scale, window size (Medium / Large / Full screen), retry on/off.

FILES (on your PC)
Eden keeps the emulated SD card in its data folder (File > Open Eden Folder > sdmc;
on some builds that folder is AppData\Roaming\lichii instead of ...\eden).
The mod writes there:
  sdmc/LTDTroubleMenu/log.txt       everything from the Log tab (copy/paste from here)
  sdmc/LTDTroubleMenu/state.txt     written by Log tab > "Save snapshot" (all Miis + log)
  sdmc/LTDTroubleMenu/settings.txt  your settings

UNINSTALL: uncheck it in Add-Ons or delete the folder.
