# 3ds-menu

A game menu for the Nintendo 3DS that puts your **3DS, DS and Game Boy Advance** games on one
shelf: a carousel of box art you browse on the top screen, each game's details on the
touchscreen, and an open-the-box view with the case, its manual and its cartridge. It is modelled
on the menu of the SAROO Saturn ODE.

It runs from the Homebrew Launcher on a 3DS with Luma3DS, and is built and tested on an
**Old 3DS XL**.

## Screens

Mockups of the menu's screens, top and touchscreen together. The games and their covers are
made up for these pictures; on your 3DS the menu shows your own games with their real box art.

| | |
|---|---|
| <img src="docs/images/home.png" width="420" alt="The system screen: a tile per system, the player at the top left, the chosen system's summary on the touchscreen"> | <img src="docs/images/carousel.png" width="420" alt="The carousel: a system's boxes on the top screen, the chosen game's details and button prompts on the touchscreen"> |
| **Systems**: a tile per system, and who's playing | **Carousel**: browse on top, the game's details below |
| <img src="docs/images/grid.png" width="420" alt="The grid: every cover at once, the chosen one outlined"> | <img src="docs/images/box.png" width="420" alt="The box view: the case turned in 3D, what's in the box on the touchscreen"> |
| **Grid**: every box at once | **Box view**: front, back, inside and cartridge |
| <img src="docs/images/achievements.png" width="420" alt="A game's achievements: the list on top, the chosen one in full below"> | <img src="docs/images/gba.png" width="420" alt="The Game Boy Advance shelf: cardboard boxes on top, the game's achievements and saves below"> |
| **Achievements**: checked offline, unlocks in green | **Game Boy Advance**: played inside the menu |

## Install

Download the latest `3ds-menu-<version>.zip` from
[Releases](https://github.com/Zach-Houston/3ds-menu/releases), unzip it to your SD card, and
start **Game Shelf** from the Homebrew Launcher. [docs/INSTALL.md](docs/INSTALL.md) has the
whole setup: what you need first, where ROMs go, the controls, and the optional box art,
achievements and game info.

## Features

- **One library, three systems.** Installed 3DS titles, DS ROMs (started through
  TWiLight Menu++) and GBA ROMs (played inside the menu), each system its own carousel.
- **Box art everywhere.** A carousel and a 7-wide grid of covers; sort by name, recently or most
  played, region, rating or release year; filter by genre, region and language; favourites.
- **The box view.** The case turns in 3D, opens to its inside (the booklet's real cover, the
  cartridge in its well), and zooms to the full-size front, back and cartridge. GBA games get a
  cardboard box and a 3D cartridge.
- **Manuals.** Scanned instruction booklets, page by page, with zoom and a touch overview.
- **Achievements, offline.** RetroAchievements sets, checked locally on DS games (by a small
  engine on the DS's ARM7, loaded by a modified nds-bootstrap) and on GBA games (by the menu).
  Unlocks stay on the SD card: nothing is ever sent to RetroAchievements. Per-game and per-user
  progress, mastered and beaten awards, an in-game achievements page on DS games.
- **GBA games in the menu.** gpSP (libretro) with its ARM dynarec, a pause menu, sharp scaling
  (pixel-perfect or full height), per-user saves, and frame skipping that keeps full speed on an
  Old 3DS.
- **Users.** Each person gets their own saves, plays, favourites, unlocks and picture; a profile
  screen with stats and recent unlocks.
- **Genre, year, rating** for DS and GBA games from LaunchBox's games database, a battery and
  clock indicator, and synthesized menu sounds.

The design follows two rules: the top screen is what you browse and the touchscreen tells you
about it, and every action has a button (touch is only a shortcut).

## What's not included

This repository is only code. It contains **no games, no BIOS files, no box art, no manuals and
no achievement data**, and none is downloaded by the menu itself:

- **Games**: use your own dumps of games you own.
- **Box art and manuals**: built on your PC by `tools/boxtool` from art sets you supply (the
  EmuMovies DS and GBA sets, No-Intro naming). The packs it makes are for your own SD card.
- **Achievement sets**: fetched by `tools/ratool` with your own RetroAchievements account.
- **gpSP**: fetched from libretro and built at a pinned commit by `gba/build.sh`.

## Requirements

- A 3DS with **Luma3DS** (Rosalina is used for the GBA dynarec's cache maintenance) and the
  **Homebrew Launcher**.
- **TWiLight Menu++** and **nds-bootstrap** for DS games. Achievements on DS games need the
  modified nds-bootstrap built from `ra/ndsb` (installed as `nds-bootstrap-nightly.nds`).
- `sdmc:/3ds/dspfirm.cdc` for sound (Rosalina menu → Miscellaneous options → Dump DSP firmware).

## Building

The build uses devkitPro (libctru, citro2d/citro3d, 3ds-libjpeg-turbo) inside WSL Ubuntu. Once
devkitPro's pacman is installed there ([devdocs/README.md](devdocs/README.md#building) has the
steps):

```
wsl -d Ubuntu -u root -- dkp-pacman -S 3ds-dev 3ds-libjpeg-turbo
wsl -d Ubuntu -- bash /mnt/c/<path to>/3ds-menu/build_wsl.sh
```

This makes `out/3ds/menu/menu.3dsx` (the first build also fetches and builds gpSP). Copy
`out/3ds/menu/` to the SD card's `/3ds/menu/` and start it from the Homebrew Launcher. ROMs go
in `/roms/nds/` and `/roms/gba/` by default (`config.ini` can list other folders).

The PC tools (Python 3):

| Tool | Makes |
|---|---|
| `tools/boxtool/boxtool.py` | The art packs (fronts, backs, spines, cartridges), zoom pictures and manuals |
| `tools/ratool/ratool.py` + `tools/ralean/` | Achievement sets for your ROMs, compiled for the compact engine |
| `tools/gameinfo/gameinfo.py` | Genre, year, rating and players from LaunchBox's `Metadata.zip` |
| `tools/avatartool/avatartool.py` | User pictures |
| `ra/ndsb/build.sh` | The modified nds-bootstrap with the achievements loader |

## Documentation

The developer docs start at [devdocs/README.md](devdocs/README.md): the screens, the SD card
layout, the art pipeline, and separate pages for [achievements](devdocs/achievements.md),
[GBA games](devdocs/gba.md), [users](devdocs/users.md) and
[TWiLight Menu++](devdocs/twilight.md).

## Credits

- [gpSP](https://github.com/libretro/gpsp) (libretro): the GBA emulator, GPL v2 or later.
- [nds-bootstrap](https://github.com/DS-Homebrew/nds-bootstrap): DS games from the SD card, GPL v3;
  `ra/ndsb` holds this project's changes to it. Following nds-bootstrap's guidelines, these
  changes are not meant for upstream.
- [TWiLight Menu++](https://github.com/DS-Homebrew/TWiLightMenu): starts the DS games.
- [rcheevos](https://github.com/RetroAchievements/rcheevos) (MIT, in `ra/rcheevos`) and
  [RetroAchievements](https://retroachievements.org): the achievement sets' format and data.
  This project is not affiliated with RetroAchievements and sends nothing to it.
- [libctru, citro2d, citro3d](https://github.com/devkitPro) (zlib) and libjpeg-turbo.
- The [LaunchBox games database](https://gamesdb.launchbox-app.com) for genres, years and ratings.
- The SAROO Saturn ODE menu, whose design this follows.

## License

This project is licensed under the **GNU General Public License v3.0 or later**
([LICENSE](LICENSE)), which fits the GPL code it builds on: gpSP (GPL v2 or later) is linked
into `menu.3dsx`, and `ra/ndsb` changes nds-bootstrap (GPL v3). Third-party code keeps its own
licence: rcheevos (`ra/rcheevos`, `ra/include`) under MIT ([ra/LICENSE](ra/LICENSE)), and
`ra/rhash/md5.*` under its author's licence in those files.

Nintendo 3DS, Nintendo DS and Game Boy Advance are trademarks of Nintendo. This project is not
affiliated with or endorsed by Nintendo.
