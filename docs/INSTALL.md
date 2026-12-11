# Installing 3ds-menu

3ds-menu installs as a homebrew app called **Game Shelf**. You start it from the Homebrew
Launcher. It works on its own, and gets better with three optional extras you build on a PC:
box art and manuals, achievements, and genre/year/rating.

## 1. Before you start

- **A 3DS with Luma3DS** (custom firmware) and the **Homebrew Launcher**. If you don't have
  them yet, follow the [3DS Hacks Guide](https://3ds.hacks.guide). The app is built and tested
  on an Old 3DS XL, and should also run on the New 3DS family.
- **For DS games: TWiLight Menu++**, installed as a title on the HOME Menu (its CIA, through
  FBI or Universal-Updater). Game Shelf starts DS games through it.
- **For sound: the DSP firmware.** Open the Rosalina menu (**L + Down + SELECT**), go to
  *Miscellaneous options* and choose *Dump DSP firmware*. This writes
  `/3ds/dspfirm.cdc`. Without it, everything works but there's no sound.
- **Your own games**, dumped from cartridges you own. Nothing is downloaded for you.

## 2. Install the app

1. Download `3ds-menu-<version>.zip` from the
   [releases page](https://github.com/Zach-Houston/3ds-menu/releases).
2. Unzip it to the root of your SD card. You should end up with `/3ds/menu/menu.3dsx`.
3. Put your ROMs on the SD card:

   | System | Default folders |
   |---|---|
   | DS (`.nds`) | `/roms/nds/`, `/roms/ds/`, `/nds/` |
   | GBA (`.gba`) | `/roms/gba/`, `/gba/` |

   Subfolders are searched too (two levels deep). Folders starting with `.` or `_` are skipped.
   To use other folders, create `/3ds/menu/config.ini` with one `rom_dir=` line per folder:

   ```ini
   rom_dir=/roms/nds
   rom_dir=/roms/gba
   rom_dir=/Games/DS
   ```

   A `config.ini` replaces the default folders, so list every folder you use.

   Your installed 3DS games appear on their own.
4. Put the card back, open the Homebrew Launcher and start **Game Shelf**.

The first start reads all your games, which can take a moment with a big library.

## 3. Using it

The top screen is what you browse. The touchscreen tells you about the selection, and its last
line shows the buttons you can press. You can tap those prompts, but every action has a button.

| Where | Buttons |
|---|---|
| **Systems** | ◀▶ choose a system · **A** open it · ▲ choose who's playing · **START** Options |
| **Carousel and grid** | ◀▶ move · **L/R** page (All, Recent, New, Favourites…) · **A** open the box · **X** play now · **Y** switch carousel/grid · **SELECT** sort and filter · **START** Options · **B** back |
| **Box view** | ◀▶ front, back, inside, cartridge · **A** play · **X** manual · **Y** zoom · **R** flip · **SELECT** achievements · **B** back |
| **Playing a GBA game** | **X** pause menu (achievements, screen size, save and quit) |
| **Playing a DS game** | nds-bootstrap's own in-game menu: **L + Down + SELECT** |

Users: if more than one person plays, press **B** on the systems screen to reach "Who's
playing?" and choose *New user*. Each user gets their own saves, plays, favourites and
achievements, and with two or more users the menu asks "Who's playing?" at start-up.

## 4. Optional: box art, manuals and zoom pictures

Without these, every game shows as a coloured card with its name. To show real boxes, build the
art on a PC with `tools/boxtool` (Python 3, `pip install pillow pymupdf`, and 7-Zip for RAR
sets). It takes art sets with No-Intro file names, such as the EmuMovies DS and GBA sets:
Boxes-2D, Boxes-Back, Boxes-Spine, Game Media-2D, and optionally Game Manuals.

Give it your ROM folders and the sets. Pass the DS and GBA ones in the same run: each pack
holds both systems.

```
python tools/boxtool/boxtool.py --roms <DS ROM folder> --roms <GBA ROM folder> --out out/3ds/menu ^
    --fronts <DS Boxes-2D> --fronts <GBA Boxes-2D> ^
    --backs <DS Boxes-Back> --backs <GBA Boxes-Back> ^
    --spines <DS Boxes-Spine> --spines <GBA Boxes-Spine> ^
    --carts <DS Game Media-2D> --gbacarts <GBA Game Media-2D folder> ^
    --manuals <DS Game Manuals> --zoom
```

boxtool only reads the ROMs (their names and headers). Copy what it writes in `out/3ds/menu/box/`
to `/3ds/menu/box/` on the SD card. A set whose name says "Game Boy Advance" or "GBA" is
used for GBA games, any other for DS games. A RAR set works, but extracting it to a folder first
is much faster.

## 5. Optional: achievements

Game Shelf checks RetroAchievements sets **offline**, on your 3DS: unlocks are kept on the SD
card and never sent to RetroAchievements. To get the sets you need a free RetroAchievements
account and, on Windows, WSL with Ubuntu and gcc (`sudo apt install build-essential`) for the
compiler that packs each set.

1. Build the set compiler once:
   `wsl -d Ubuntu -- bash /mnt/c/<path to>/3ds-menu/tools/ralean/build.sh`
2. Fetch and compile the sets for your ROMs (run it once per ROM folder):

   ```
   python tools/ratool/ratool.py --roms <ROM folder> --user <your RetroAchievements name>
   ```

   It asks for your password with a prompt that doesn't show it, uses it once to sign in, and
   doesn't store it.
3. Copy `out/3ds/menu/ra/` to `/3ds/menu/ra/` on the SD card.

**GBA games** then show and unlock achievements as you play. **DS games** also need a modified
nds-bootstrap, because their achievements are checked on the DS's own processor. It isn't in
the release: build it with `ra/ndsb/build.sh` (see
[devdocs/achievements.md](../devdocs/achievements.md)) and copy
`out/_nds/nds-bootstrap-nightly.nds` to `/_nds/` on the SD card. Game Shelf uses it only for
games with achievements, and your normal nds-bootstrap for everything else. A TWiLight Menu++
update may replace it, in which case copy it again.

## 6. Optional: genre, year and rating

`tools/gameinfo` adds genres (for the Genre filter), release years and community ratings (for
the Rating sort) from LaunchBox's free games database. Download `Metadata.zip` from
<https://gamesdb.launchbox-app.com>, then:

```
python tools/gameinfo/gameinfo.py --metadata Metadata.zip --roms <DS ROM folder> --roms <GBA ROM folder>
```

Copy `out/3ds/menu/gameinfo.txt` to `/3ds/menu/gameinfo.txt`.

## Troubleshooting

- **No sound:** dump the DSP firmware (step 1). The GBA player's touchscreen says
  "no sound" when it's missing.
- **DS games don't start:** TWiLight Menu++ must be installed as a HOME Menu title, not only as
  a homebrew app. To start a DS game, Game Shelf changes a few of TWiLight's settings and puts
  them back the next time it starts. If you open TWiLight from the HOME Menu in between, it
  starts that game again; hold **B** while it starts to get TWiLight's own menu.
- **GBA games are slow:** Game Shelf uses gpSP's fast recompiler, which needs Luma3DS's Rosalina.
  Without it, games fall back to the much slower interpreter. On an Old 3DS a few heavy games
  skip some frames to keep full speed; the touchscreen shows the speed and frame rate.
- **A game has no box:** the art sets have nothing under its name. You can borrow another
  version's art with a line in `/3ds/menu/box/alias.txt`: the ROM's file name, a tab, then the
  other ROM's file name (without `.nds`; GBA names keep `.gba`).
- **Your data:** everything Game Shelf keeps (saves of GBA games, plays, favourites, unlocks,
  users) is under `/3ds/menu/`. Back that folder up with your saves.
