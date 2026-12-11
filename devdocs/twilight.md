# Starting DS games through TWiLight Menu++

Researched 2026-11-28 from the sources (TWiLightMenu @ceaf23e, nds-bootstrap @3f740a4,
YANBF @bcd13c7, NTR_Forwarder @722da5c). Not yet tested on hardware.

## How `launch.c` does it

1. Checks TWiLight Menu++'s CIA is installed: title `0004800453524C41` on NAND (its DSi title
   is `00030004-53524C41` "SRLA", `booter/Makefile`; the 3DS ID follows the usual
   TWL-to-CTR conversion and appears in Activity Log dumps, not in TWiLight's own source).
2. Saves the current values of the keys below to `/3ds/menu/twilight_restore.ini` (unless an
   earlier launch's are still there), `-` for a key that was missing.
3. Writes in `sd:/_nds/TWiLightMenu/settings.ini`, section `[SRLOADER]`
   (`universal/source/common/twlmenusettings.cpp`):
   * `ROM_PATH = sd:/roms/nds/<file>.nds` (must start with `sd:`)
   * `PREVIOUS_USED_DEVICE = 0` (SD card)
   * `LAUNCH_TYPE = 1` (a ROM through nds-bootstrap)
   * `AUTORUNGAME = 1`
   * `HOMEBREW_BOOTSTRAP = 0` (retail; 1 = nds-bootstrap-hb)
   * `DSI_SPLASH = 0` (the splash runs before the autorun check)
   * `SHOWLOGO = 0` (TWiLight's own boot logo: added 2026-11-30 after the user's first DS test,
     "3 different menus, probably like 1 minute total"; a restore file from an older build
     without this key gets it added before it's changed, so it always goes back)
   * `BOOTSTRAP_FILE = 1` (nightly) only for a game with achievements: our nds-bootstrap fork is
     installed as `sd:/_nds/nds-bootstrap-nightly.nds` ([achievements.md](achievements.md)).
     TWiLight's per-game setting for it, if you set one, wins.
4. APT jump to the title. TWiLight's `title/arm9/source/main.cpp` sees autorun and calls
   `lastRunROM()`, which writes `sd:/_nds/nds-bootstrap.ini` and runs nds-bootstrap.
   Holding B while it starts cancels the autorun (TWiLight's menu appears instead).
5. At the menu's next start, `launch_restore()` puts the saved values back and deletes the
   file. Until then, starting TWiLight from HOME boots the same game again. `AUTORUNGAME` is
   never put back as 1: on 2026-11-30 a card had a saved `AUTORUNGAME = 1` (with
   HeartGold) though they never turned TWiLight's autoboot on (cause not found; the card's file
   was corrected by hand), and TWiLight from HOME must show its menu.

The INI editor keeps every other line, CRLF line ends and other sections as they were (checked
with a host build: launch, launch again, restore gives back the original file byte for byte).

## Saves

By default (`SAVE_LOCATION = 0`) a ROM's save is `<rom folder>/saves/<rom name>.sav`
(`.savN` with a per-game save number). TWiLight creates or pads it if missing. The profiles
feature will copy each player's save there before a launch and back afterwards.

## Leaving the game

HOME doesn't open the HOME Menu in DS mode: it pauses, and OK closes the game and goes to the
HOME Menu (as does POWER). So the menu only gets control back when it's started again, which is
why the restore happens at start-up. nds-bootstrap's L+R+Down+B (2 s) returns to TWiLight's
menu, which may not work on an Old 3DS.

## Alternative if this proves fragile

YANBF's bootstrap CIA (`0004800546574452`) boots the path written to
`sdmc:/_nds/ntr-forwarder/path.txt` via `sd:/_nds/ntr-forwarder/sdcard.nds`, without touching
TWiLight's settings. It needs that CIA and NTR_Forwarder's files installed.
