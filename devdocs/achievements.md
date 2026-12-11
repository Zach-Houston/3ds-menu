# Achievements on DS and GBA games

GBA games are checked by the menu itself while it runs them: [gba.md](gba.md), "Achievements".
The rest of this page is about the DS, whose games run outside the menu.

Built 2026-11-28, and running on hardware since 2026-11-30. SAROO's local achievements are the
model (SAROO-custom's `devdocs/12-achievements.md`, 14 for the menu panel, 15 for the compact
engine). Like SAROO's they are local only: the sets come from RetroAchievements, the
unlocks stay on the SD card, nothing is sent back. RA accepts unlocks only from its approved
emulators, and there are no hardcore rules here.

## Why it works this way

A DS game runs natively in the 3DS's DS mode, through TWiLight Menu++ and nds-bootstrap. The
menu (and all of the 3DS side) is shut down while it plays, so the checking has to run on the
DS's own CPUs. SAROO had a spare processor (the cartridge's MCU); here there's none, so:

* the conditions are compiled on the PC into SAROO's compact form (`ra/lean.c`, a port of
  rcheevos's evaluation checked against rcheevos there; about a tenth of rcheevos's memory);
* a small module (`ra/dsmod`, 16 KB) evaluates them on the **ARM7** every VBlank, reading the
  game's main RAM directly (no log, no shadow: the ARM7 sees the same RAM as the ARM9). The ARM7
  is mostly idle in DS games (sound, touch, the card engine);
* it lives in the DSi's **WRAM-B** (`RA_BASE` 0x03750000 to 0x03780000, 192 KB, fast 32-bit
  memory), which DS games don't know about and nds-bootstrap only borrows for a ROM file table
  cache and the end of a ROM it keeps whole in RAM: both are capped below `RA_BASE` when
  achievements are on (`dsiWramLimit`). Just before a DS-mode game starts, nds-bootstrap's ARM9
  loader hands WRAM-B and -C to the **ARM9** (its card engine reads that cached data); the fork
  keeps WRAM-B's slots 2-7 (our 192 KB) with the ARM7 (`arm9_raKeepWramB`). Found in the first
  hardware test (2026-11-30, New Super Mario Bros.): without it the module loaded, then vanished
  from the ARM7 when the game started (`last.txt`: 112 active, 0 frames; no in-game entry);
* our **fork of nds-bootstrap** (`ra/ndsb`: about 40 changed lines and one new file) loads the
  module before the game starts and calls it from its ARM7 VBlank handler.

## The pieces

| Piece | Where | What |
|---|---|---|
| `tools/ratool/ratool.py` | PC (Windows Python) | Hashes ROMs (RA's DS rule), finds their sets in RA's public hash library, downloads them with your login, writes `<ROM>.txt`, `.lean`, `.bdg` |
| `tools/ralean` | PC (WSL, gcc) | rcheevos parses a set, `lean_compile()` compacts it, the blob is loaded back as the DS will load it; drops what the module can't check |
| `ra/dsmod` | DS ARM7 | The module: `start.s` (header, entry points, its own stack), `mod.c` (load, the per-frame check, the out sector), `ractl.h` (the shared formats) |
| `ra/ndsb` | nds-bootstrap | `apply.py` (the changes), `ra_loader.c` (the loader's part), `build.sh` |
| `source/ra.c/.h` | 3DS menu | Collects the last session, writes `NDSRA.BIN` before a launch, the box view's set and badges |
| `source/boxview.c` | 3DS menu | The Back stop's panel, the details on the touchscreen |

## A session

1. **Launch** (`ra_prepare()`, from `launch_ds()`): for a DS game with `MENU_DIR/ra/<ROM>.lean`
   and our fork installed (`sd:/_nds/nds-bootstrap-nightly.nds` whose banner title says
   "achievements"), the menu writes `sd:/NDSRA.BIN`. That holds a 512-byte header (the ROM's
   game code and header CRC, the launch time, the ROM's name), the module, the blob and the ids
   already unlocked, then an empty out sector. It sets TWiLight's `BOOTSTRAP_FILE = 1`
   (nightly) for this start, put back at the menu's next start with the other keys
   ([twilight.md](twilight.md)).
2. **nds-bootstrap's loader** (`raProbe()`, `raStart()` in `ra_loader.c`). It acts only for a DS
   game (not one in DSi mode) that uses the usual ARM7 card engine (`CARDENGINEI_ARM7_LOCATION`),
   with the DSi WRAM, the colour LUT off and everything on the SD card.
   * It finds `NDSRA.BIN` in the root (`getBootFileCluster`) and checks the game code, the
     header CRC and the version.
   * It caps its own WRAM use below `RA_BASE`.
   * Once everything else is loaded, it writes and reads back a test word at `RA_BASE`. It
     copies the module to `RA_MOD_BASE` and calls its `init()`, which loads the blob from the
     file through the loader's `fileRead`, then the unlocked ids and the out sector. A session
     the menu hasn't collected yet keeps its unlocks.
   * It writes the out sector once ("loaded", or the error), stores its `aFile` for the file in
     the control block, and sets bit 26 (`raActive`) of the card engine's `valueBits`.
   * Anything wrong, and the game starts as it would without the file. When the file is this
     game's but achievements can't run (a DSi-mode game, another card engine, no free DSi WRAM,
     the colour LUT, a flashcard; the WRAM test or the module failing), `raStart()` writes an
     out sector with `RA_ST_REFUSED` and the reasons as `RA_REFUSED_*` bits in `err`, so the
     menu's next start says why (the status line, `last.txt`). A file for another game is left
     alone.
3. **Every VBlank** (`raFrame()` in the card engine, after the cheat engine):
   * The module's `frame()` runs `lean_do_frame()` on its own stack in WRAM. The game's IRQ
     stack is small and isn't ours (SAROO's lesson).
   * It times itself in scanlines (`REG_VCOUNT`, 63.5 µs each).
   * An unlock goes into the out sector. When the out sector changed (an unlock; the first
     frame; every 5 minutes for the timings), the card engine writes those 512 bytes back into
     the file. It takes the same lock as ROM reads and saves (`tryLockMutex(&saveMutex)`); if
     that's taken, it tries next frame. The file is already its full size, so nothing is
     allocated mid-game.
   * Three frames in a row over `limit_lines` (60, about 3.8 ms) and it stops for the session
     (`RA_ST_TOO_SLOW`), so a set too big for the ARM7 can't wreck the game.
4. **Next start** (`ra_start()`, before the scan):
   * The unlocks not yet in `MENU_DIR/ra/unlocks.txt` are added (`<ROM>\t<id>\t<Unix time>`:
     the launch time plus frames / 60).
   * The status line says what happened, for example "2 achievements unlocked in Contact", or
     why nothing did.
   * `MENU_DIR/ra/last.txt` gets the module's numbers (state, frames, slowest and average frame
     in scanlines, heap, writes) for testing.
   * `NDSRA.BIN` is deleted.

## Files

On the SD card, under `/3ds/menu/ra/` (from `ratool`; copy only your games'):

* `<ROM>.txt`: the set, SAROO's format. `RA1`, a `game` line (id, title, count, points), an
  `ach` line per achievement (id, points, type, badge, title, description, conditions,
  tab-separated). Then `skip` lines for what the module doesn't check (id, why: `arm9`, `room`,
  `parse`).
* `<ROM>.lean`: the compiled set (`lean_write()`; `ra/lean.c` has the format).
* `<ROM>.bdg`: the badges. `BDG1`, u32 count, u16 32, u16 32, u32 0, the ids, then each one's
  32×32 RGB565 texture (tiled as boxtool's) and its locked form.
* `unlocks.txt`, `last.txt`: the menu's own.

Plus `sd:/_nds/nds-bootstrap-nightly.nds` (the fork) and, during a session, `sd:/NDSRA.BIN`
(`ractl.h` has the format).

## The panel

### The achievements view (`raview.c`, 2026-11-29)

The user found the box view's six-row panel too slow to go through ("it's too hard to go
through each achievement one-by-one in that list"). So each game has a screen of its own,
SAROO's game screen (`SAROO-custom/devdocs/13-achievements-menu.md`, the settled list form) on
two screens:

* **Top**: the header `ALL ACHIEVEMENTS   L / R` and `3 / 75`, the completion bar under them,
  then seven rows of 30 px: the badge at 26 px, the title (green when unlocked, faint when not
  checked on the DS), the description on one line, the points and the unlock date (or why it
  isn't checked) at the right; a scroll bar at the right edge.
* **Touchscreen**: the game and its points, then the highlighted achievement in full: the badge
  at 48 px, the title on two lines, its points and type (Progression, Win condition,
  Missable), the description on up to four lines, when it was unlocked. Play and Back.
* **Keys** (the redesign's D7): Up/Down move (wrapping), Left/Right a screenful, L/R the pages
  (SAROO's: All · Unlocked · Locked · Progression · Win conditions · Missable, from RA's type),
  SELECT the Sort panel (Set order · Unlocked first · Points, high first · Most recent; kept in
  `state.txt` as `ach.sort`), START Options (Play, Sort, Back), A plays, B back. The prompts
  along the touchscreen's bottom.
* **Each user's** ([users.md](users.md)): the unlocks are in the user's `ra/unlocks.txt` (u0's
  is `/3ds/menu/ra/unlocks.txt`, as before). A session's unlocks go to whoever started the game.
* **Progress for the lists**: `tools/ratool` also writes `/3ds/menu/ra/index.txt`
  (`<ROM>\t<achievements>\t<points>\t<progression ids>\t<win condition ids>` a set, ids
  comma-separated or `-`), which the menu reads once at start-up for the pages, sorts and awards
  (opening hundreds of `.txt` files in one folder would be slow).

### Points, beaten and mastered (2026-11-30; mockups E1 to E5)

The user: "track all achievement points from 3ds+ds+gba on the user profile, as well as
displaying easy-to-see achievement points per-game (as well as something special if a user
masters the game)", with "a mario-style coin".

* **Points**: each unlock keeps its points: `unlocks.txt` lines are `<ROM>\t<id>\t<time>\t<points>`
  (`collect()` looks them up in the set). An older line without them is looked up in the set when
  needed (`game_state()`).
* **Beaten** (RetroAchievements' rule): every progression achievement, and a win condition if the
  set has any; a set with neither has no Beaten. **Mastered**: every achievement.
* **Per game** (`ra_index()`): `pts_got / pts_total`, `beaten`, `mastered`, the first and latest
  unlock. The game's details: "3 / 125 · (coin) 28 / 1347" in gold when mastered, silver when
  beaten, the bar too; a mastered or beaten game gets a panel ("★ Mastered 28 Nov 2026 / All 125
  achievements and 1347 points, in 41 days"). Its box in the carousel and the grid: a gold frame
  with a star at its corner (mastered) or a silver frame (beaten); "★ MASTERED" / "BEATEN" under
  the carousel's name; the achievements view's header the same.
* **Per user** (`ra_user_totals()`, from their `unlocks.txt`: every system's, so GBA's add up
  when it comes; RetroAchievements has no 3DS sets): points, unlocks, games, mastered, beaten.
  Home: the points by the user's name; the system's share on the touchscreen ("128 unlocked ·
  (coin) 1,377", "1 mastered · 2 beaten": beaten counts those not also mastered). "Who's
  playing?": the points under each name, and three figures (points, mastered, beaten).
* **The coin**: an original 12×16 pixel-art sprite (outline, three golds, a shine, a slot), drawn
  rectangle by rectangle (`ui_coin()`, `ui_points_right()` in `ui.c`; the canvas's E5 at 8×).
* **Ways in**: Achievements in the game's Options (START in the carousel or the grid), and
  SELECT in the box view. B goes back to where you came from.

### The box view's panel (until the redesign, 2026-11-29)

The box view's own list is gone: its touchscreen shows the achievements' count and bar, SELECT
opens this view. Before, at the box view's Back stop (SAROO's place for it), the achievements crossfade in where "What's
in the box" was. A header shows `3 / 32` and a green completion bar. Six rows each have the
badge (the locked form when locked), the title (green when unlocked) and the points. Up/Down
move the highlight and wrap; the list scrolls. On the other stops the list has an
"Achievements 3 / 32" row.

SAROO's details pop-up is the touchscreen here, because there are two screens. It shows the
badge, the title, the description on two lines, the points, and when it was unlocked (or
"Locked", or why it isn't checked on the DS). A stays Play.

Badges are read from the `.bdg` a few a frame as rows ask for them (`ra_frame()`, after
`C3D_FrameBegin`), so opening the box doesn't stall.

## In the game: nds-bootstrap's menu (2026-11-30; the canvas's I1)

The user: "add an achievement thing in the DS in-game menu". The 3DS menu isn't running during
a DS game, but nds-bootstrap's own in-game menu is (L + Down + SELECT by default; nds-bootstrap's
`HOTKEY`): the game paused, the menu on the bottom screen in its 8×8 font, 32×24 characters.
Our fork adds an **Achievements** entry there (second, after Return to Game) when the game has
its achievements on, and a page: 16 to a screen, unlocked ones green with a star (this
session's too), the rest grey (darker: can't be checked on the DS), points at the right; the
highlighted one's description below. Up/Down move, Left/Right or L/R a page, B back. Text only:
there's no room for badges.

* **The list** (`ra_prepare()`, `make_titles()`): the menu writes a `RaTitle` (128 bytes: id,
  points, flags, title, description) per achievement into `NDSRA.BIN` after the unlocked ids
  (`RaFileHdr.titles_off`, `ntitles`, in what was reserved: an older fork ignores them, and the
  new fork with an older menu's file shows no entry). Text is cut to fit and made plain ASCII
  (`to_ascii`: accents dropped, curly quotes and dashes plain). The user's unlocks are marked.
* **The ARM7** (`raMenuPage()` in the card engine, `apply.py`): the in-game menu's command
  `RACH` (`sharedAddr[0]` the ARM9's `RaMenuPage`, `[1]` the first row, `[2]` how many) reads
  those rows from the file with `fileRead`, as the menu's Manual reads its text, and marks
  this session's unlocks from the out sector. `RaCtl.titles_off`, `ntitles`, `nprior` come from
  the loader (`raStart`).
* **The ARM9** (`achievementsMenu()` in `arm9_igm/source/inGameMenu.c`, `apply.py`): asks
  once the ARM7 is in its menu loop (it has replaced `REDY` with the keys; asked sooner, the
  ARM7 would take the command for an exit), flushing and invalidating its cache around the
  page. The menu binary is 31,684 of its 39,936 bytes.

## What it can't do (yet)

* **The WRAM-B handover, found on hardware 2026-11-30.** Just before a DS-mode game starts,
  nds-bootstrap's ARM9 loader hands WRAM-B and -C to the ARM9 (`transferToArm9()` for all 16
  slots), and the module vanished (loaded, 0 frames). The fork keeps the slots that lie in
  0x03750000-0x0377FFFF with the ARM7. The slots' places are in their MBK bytes (bits 2-4, 32 KB
  steps from 0x03740000) and nds-bootstrap's go in **reverse** (`initMBKARM9`: slot 0 at
  0x03778000, slot 7 at 0x03740000), so the fork reads each slot's place rather than assuming.
  The first try kept slots 2-7 by number, which is 0x03740000-0x0376FFFF: the module's control
  block and code stayed, but its stack (the top 2 KB) went to the ARM9, and its first frame
  crashed the ARM7 (Mario Kart DS on a white screen; then, with the diagnostic below, 10 s of
  play and then the sound stuck). Found with a diagnostic: the card engine counts VBlanks into
  the out sector (`vblanks`) for `RA_DRY_VBLANKS` (now 1 s) before the module's first frame and
  writes `entered = 1` just before it; `last.txt` showed 601 VBlanks, entered, 0 frames.
* **The ARM9's data cache.** The game's ARM9 may keep a value it just wrote in its 4 KB
  write-back data cache for a while; the ARM7 sees it once it's written back. Achievements on
  a value that changes and changes back within a few frames could be missed. Untested; the
  hardware test will tell. The cure would be the ARM9 card engine flushing the cache each
  frame, or running the check there.
* **The Data TCM** (RA's $1000000) is the ARM9's own: achievements reading it are dropped
  (`skip ... arm9`) and shown as not checked.
* **DSi-mode games** (DSi-enhanced ones running in DSi mode, DSiWare), games on a flashcard, the
  colour LUT, and other ARM7 card engines (`ALTERNATIVE`, `TWLSDK`): off.
* **Time.** A big set may take more than the ARM7 can spare. `last.txt` will show the real
  numbers; SAROO trims sets to a measured budget (`hook_budget`) and the same could be done
  here in `ralean`.
* **No notification** in the game: an unlock shows in the in-game menu's Achievements page, and
  at the menu's next start. A sound or a screen flash from the ARM7 is possible later.
* **Leaderboards and rich presence**: not compiled (as SAROO).
* **Starting the same game again from TWiLight** before the menu: the unlocks are kept (the
  module carries over the out sector). Another game started from TWiLight: the fork ignores the
  file (wrong game code); the menu collects it at its next start.

## Building and tests

* `build_wsl.sh` builds the module (`ra/dsmod/build.sh`) and embeds it (`source/ndsra_mod.s`).
* The fork: `wsl -d Ubuntu -- bash /mnt/c/<path to>/3ds-menu/ra/ndsb/build.sh` →
  `out/_nds/nds-bootstrap-nightly.nds`. It clones nds-bootstrap at 3f740a4 into
  `~/src/nds-bootstrap`, branch `achievements`, and applies `apply.py`. It builds with
  nds-bootstrap's own CI toolchain (`devkitpro/devkitarm:20241104`, unpacked by `pull_dkp.sh`
  into `~/dkp-20241104` without Docker), because today's libnds 2 lacks headers it uses. The
  system's devkitPro stays for the menu.
* nds-bootstrap's `AI-GUIDELINES.md` asks that AI-written changes not go upstream as they are:
  this fork is for personal use only.
* `tools/ralean/build.sh` → `out/ra/ralean`. `ralean set.txt out.lean --check N` runs rcheevos
  and the compact engine side by side on N frames of changing fake RAM. On a test set of every
  condition kind, 200,000 frames: the same 6 unlocks in the same order. A set too big for the
  module's heap, or for the compact form itself (more than 65,535 of something: `LEAN_E_TOO_BIG`),
  loses its longest achievements a fiftieth at a time until it fits (`skip ... room`).
* A full run over No-Intro's DS names (2026-11-28): 645 sets, 43,134 achievements, 260 not checked (88 read the
  ARM9's memory, 172 no room; most of those in Fire Emblem: Shadow Dragon (Europe), Etrian
  Odyssey / Sekaiju no Meikyuu and The World Ends with You). Legend of Kay (Europe) has no
  `.lean`: all 15 of its achievements read the Data TCM. 218 MB.
* `tools/ralean/hosttest.sh set.lean [ids]` runs the module's own `mod.c` on the PC with a file
  laid out as the menu writes it: loading, skipping unlocked ids, recording unlocks, and
  carrying them over to a second session.
* `ratool --hash-only`: the hashes without a login. Of No-Intro's 7,168 DS names (2026-11-28),
  4,489 are in RA's hash library, the rule checked against it, and 645 have an official set
  (HeartGold/SoulSilver: game 7212; Mario Kart DS, Contact). RA knows only some dumps, by its
  own rule: New Super Mario Bros. (USA) isn't one.

### Which versions RA supports

RA links a set only to the ROMs it was checked on, often a single region. Asked directly
(`dorequest.php?r=gameid&m=<md5>`, public), RA answers 0 for a ROM it doesn't know (Contact
(USA)) and the game's id **plus 1,000,000,000** for one it knows but marks untested or
incompatible (New Super Mario Bros. (USA): 1000011729). Emulators don't load a set for either,
and the public hash library (what ratool reads) leaves both out, so ratool does the same. The
achievements' addresses usually differ between regions, so a set can't just be borrowed.

Of No-Intro's 7,168 DS names (2026-11-28), 302 games have a set for some versions only, often
Europe and not USA (Contact, NSMB, both Castlevanias, Advance Wars: Dual Strike). The list, with
the supported versions, is in `out/ra-supported-versions.txt`. Putting a supported version on
the card is the fix (most European ones include English).

## Getting the sets

```
python tools/ratool/ratool.py --roms "<SD>/roms/nds" --user YOUR_RA_NAME
```

Point `--roms` at only your games (the SD card's ROM folder works); every matched game is one
API call and its badges. The password is asked for with a prompt that doesn't show it, used once
for a session token and not stored; the replies are cached in `out/cache/ra`. Then copy
`out/3ds/menu/ra/` to the SD card's `/3ds/menu/ra/`.
