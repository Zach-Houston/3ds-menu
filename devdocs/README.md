# 3ds-menu developer docs

A game menu for the 3DS in the style of the SAROO Saturn menu: a carousel of box art, then
for each game its box, manual and achievements. 3DS, DS and GBA games; the GBA ones are played
inside the menu ([gba.md](gba.md)). Runs from the Homebrew Launcher as
`menu.3dsx` (a CIA comes later). Target: Old 3DS XL (268 MHz, about 64 MB for applications).

## Files

| File | What it does |
|---|---|
| `source/main.c` | Start-up, the main loop, leaving for a game |
| `source/games.c/.h` | The game list: installed 3DS titles (AM service, names and icons from their SMDH), DS ROMs (`.nds` files) and GBA ROMs (`.gba`) |
| `source/carousel.c/.h` | The carousel on the top screen, the game's buttons on the touchscreen; owns the shown list (the system, page, sort and filters) and the chosen game; `cover_draw()` (a cover or the placeholder card), `draw_star()` |
| `source/home.c/.h` | The home screen: a tile per system; Up chooses the one playing |
| `source/profile.c/.h` | The one playing's profile (the canvas's H1–H3): Recent unlocks, Games, Systems, their options |
| `source/pop.c/.h` | The Sort & Filter panel on the touchscreen |
| `source/menu.c/.h` | The Options menu (START) on the touchscreen |
| `source/pictures.c/.h`, `tools/avatartool/` | User pictures: `.tex` files in `/3ds/menu/users/pictures/`, made from any PNG or JPG |
| `source/library.c/.h` | Each game's plays, favourite, region and languages; the menu's saved state (`state.txt`) |
| `source/users.c/.h`, `source/userscr.c/.h` | Profiles ([users.md](users.md)): the users file, each user's folder; "Who's playing?" and Users |
| `source/grid.c/.h` | The grid: all boxes, 7 to a row; the chosen game's cover and buttons below |
| `source/boxview.c/.h` | The open box view: the case turning in perspective, its stops |
| `source/manual.c/.h` | The manual reader: JPEG sheets decoded by a thread, zoom and the touch overview |
| `source/art.c/.h` | Art: fronts, backs, spines and cartridges, read from their packs by a background thread into caches; 3DS icons |
| `source/launch.c/.h` | Starting games: 3DS titles by APT jump, DS ROMs through TWiLight Menu++ ([twilight.md](twilight.md)) |
| `source/gba.c/.h`, `gba/build.sh` | GBA games inside the menu ([gba.md](gba.md)): gpSP as a libretro core, the frame, sound, buttons, saves, the pause menu, achievements checked as the game runs |
| `source/ra_lean.c`, `source/ra_eval.c` | `ra/lean.c` and `ra/rc_eval.c` built into the menu, for the GBA games |
| `source/ra.c/.h` | Achievements on DS and GBA games ([achievements.md](achievements.md)): the last session's unlocks, `NDSRA.BIN` before a launch, a GBA game's unlocks as they happen, the box view's set and badges |
| `source/raview.c/.h` | A game's achievements view: the list on the top screen, the highlighted one in full on the touchscreen |
| `ra/` | The DS side of achievements: SAROO's compact engine and rcheevos (`lean.c`, `rcheevos/`), the ARM7 module (`dsmod/`), our nds-bootstrap fork's changes (`ndsb/`) |
| `source/ui.c/.h` | Text, rectangles, buttons, the theme's colours |
| `source/sfx.c/.h` | The menu's sound effects, made at start-up (no files): move, shelf, OK, back, open, page, flip. `out/sfx_preview.py` renders the same into a WAV |
| `tools/boxtool/boxtool.py` | EmuMovies box art → the art packs (DS and GBA) |
| `tools/boxtool/gbacart.py` | The GBA cartridge's front and back (cut-out photos in `out/gba/`) → `box/gba_cart.tex`, `gba_back.tex` |
| `tools/ratool/ratool.py`, `tools/ralean/` | RetroAchievements sets for your DS and GBA ROMs, compiled for the engine (`--ds`: the ARM7 module, `--gba`: the menu) |
| `tools/gameinfo/gameinfo.py` | Genre, year, rating and players from LaunchBox's database (DS and GBA) |
| `build_wsl.sh` | The build |

## The game list

* **3DS titles**: every application (title ID high word `00040000`) on the SD card and the game
  card, except the menu itself. Name from the SMDH's English title, art key = product code.
* **DS ROMs**: `.nds` files under the folders listed as `rom_dir=/path` lines in
  `/3ds/menu/config.ini`; without that file, `/roms/nds`, `/roms/ds` and `/nds`. Two levels of
  subfolders; folders starting with `.` or `_` are skipped. Display name = file name without
  No-Intro tags; art key = file name without `.nds`.
* **GBA ROMs**: `.gba` files, found the same way (the default folders: `/roms/gba` and `/gba`
  too; with a `config.ini`, add a `rom_dir=` line for them). Art key = file name without `.gba`.
* Sorted by name; each system's games are a list of their own (the home screen picks one).

## Screens

Copied from SAROO's menu (`SAROO-custom/devdocs/menu/`). The screens were mocked up before
they were built (the "Redesign (D)" boards since 2026-11-29; the mockups aren't public).

**The rules every screen follows** (the user, 2026-11-29: "Two screens, but the controls control
both screens" and "We can't rely solely on touch screen for the bottom screen controls"):

1. The top screen is what you browse; the D-pad moves the selection there.
2. The touchscreen tells about the selection, and ends with a strip of button prompts
   (`ui_chips()`, y 186 to 240). Tapping a prompt does what its button does
   (`ui_chips_touch()`), but every action has a button: the stylus is never needed. The
   buttons are drawn with the system font's own symbols (`ui_key()`: A B X Y L R and the D-pad
   at U+E000 to E006, E07D, E07E, as the HOME Menu shows them; START and SELECT in a pill).
3. Less-used actions are in START's Options menu (`menu.c`: on the touchscreen, Up/Down and A,
   the top screen dimmed; a row's button at its right, a dimmed row not available).
4. The same buttons everywhere: A the main action (in the game lists: open the box), B back, X a
   second action (in the game lists: play at once), Y the other view, L/R pages, SELECT Sort &
   Filter, START Options.

* **Home screen** (`home.c`, D1; 2026-11-29: the user asked to "separate 3ds/ds/gba
  completely"): where the menu starts, a tile per system (Nintendo 3DS, Nintendo DS; GBA later)
  with its three most recently played boxes and its count; Left/Right choose. The touchscreen
  tells about the chosen system: its games, the last played (its box, when, how often), the
  user's achievements there, mastered games, favourites. A opens the system's carousel (its
  carousel, grid, pages, sort, filters and chosen game are its own: nothing mixes the systems),
  B goes back to "Who's playing?" (the first screen with two or more users, [users.md](users.md)),
  START: Options (Open, Switch user, Leave the menu). The user playing at the top left, their
  picture and name. After a game the menu goes straight back to the
  system's carousel or grid on that game (`resume` in `state.txt`).
* **Carousel** (`carousel.c`, D2): Left/Right move, L/R the pages, A opens the box, X starts
  the game at once (the user, 2026-11-29: "A should open the game box and X should be the
  insta-start option"; the grid the same), Y the grid, SELECT Sort & Filter, START Options (D3:
  Open the box, Play, Read the manual, Achievements, Add to / Remove from favourites, Grid view,
  Sort & Filter, Home), B home. In the box view A plays (its main action). The touchscreen:
  "about this game" (`game_info_draw()`, shared with the grid): platform, code, region and
  language; the user's achievements with a bar; plays; what's in its box; a star when it's a
  favourite.
* **Pages, sort and filter** (SAROO's grid, `SAROO-custom/devdocs/menu/grid.md`): the pages,
  turned with L/R in the carousel and the grid: All Games, Recently Played (played from the menu,
  most recent first whatever the sort), New (never played), Favourites, and for DS With
  Achievements, In Progress (some unlocked), Mastered (all). Sort & Filter (SELECT; `pop.c`, D5,
  on the touchscreen while the list stays on top and changes at once; Up/Down a row, Left/Right
  change it, Y clears all, B or SELECT close): Sorting (Name A-Z, Recently played, Most played,
  Region, Rating (best first), Release year (oldest first), and for DS Achievements: the share
  unlocked), Genre (DS: the genres of three or more of the system's games, the biggest first, as
  SAROO's `GENRE_MIN`; a game matches any of its up to three; kept by name in `state.txt`),
  Region (Any, USA, Europe, Japan, Other), Language (Any, English, Japanese).
* **Genre, year, rating, players** (2026-11-29, the user: "filter by genre"): `/3ds/menu/
  gameinfo.txt`, written by `tools/gameinfo/gameinfo.py` (SAROO's tool for the DS) from
  LaunchBox's public database dump (`Metadata.zip`):
  `<ROM>\t<players>\t<year>\t<genre,genre>\t<rating>`, read once at start-up (`library.c`). Of
  No-Intro's 7,168 DS names, 6,817 matched (by title without tags, accents and punctuation, else without
  the subtitle when only one game has it); 27 genres. The game's details show "Genre  RPG,
  Adventure · 2009 · 4.4 / 5". The 3DS titles have none yet (no Genre row there). The region and
  languages come from the ROM name's tags (`(Europe) (En,Fr,De)`; no language list: the region's)
  or the 3DS product code's last letter. The header names the system, page and count, and the
  settings in use under it. Plays and favourites are the user's ([users.md](users.md)); the
  achievement counts come from `ra/index.txt` (`ratool`) and the user's unlocks.
* **Grid** (`grid.c`, built 2026-11-28): Y or the Grid view button. The carousel slides off to
  the left and the grid in from the right over 16 frames (`SLIDE_FRAMES` in `main.c`, eased at
  both ends; `C2D_ViewTranslate` moves each screen). Seven columns of 54×62 cells from (11, 28),
  boxes up to 46×52 standing on the cell's floor; the chosen one 112%, lifted 3 px, framed in
  the accent. The scroll eases a third of the way a frame and keeps the chosen row 2nd or 3rd
  on screen. The touchscreen (D4): "about this game" with its cover and name, and the carousel's
  prompts (Y and B back to the carousel). It asks for the covers in sight nearest-first
  (`art_want`), so they fill in from the highlight outward. Shares the carousel's list, page,
  sort and chosen game.
* **Box view** (`boxview.c`, built 2026-11-28, mockup C1, D6 since the redesign): X or Open box,
  from the carousel or the grid. The case comes out from the carousel's box (14 frames), stands
  in the middle of the top screen and turns to show its spine; the stops named under it. Stops
  (Left/Right, or a tap on the touchscreen's row of them): Front (turned 0.45 rad), Back
  (π + 0.45), Inside (the case open: the manual's cover in the lid, the cartridge in its well),
  Cart. R flips front/back, the Circle Pad turns the closed case freely, a spring (no bounce)
  follows. The touchscreen: the stops, "What's in the box" (what the packs have, the manual, the
  zoom pictures), the user's achievements. B closes it back into the carousel's box. X: the
  manual. Y: the stop's picture at full size in the reader (Front → front, Back → back, Inside
  and Cart → cartridge; Left/Right there go between the three), from `box/zoom/<ROM>.zm`.
  SELECT: the achievements view.
  * **The 3D case**: four faces (front, back, spine on the left, the plain open side) projected
    with perspective 600 about the upright axis; citro2d only draws rectangles, so each face is 20
    vertical strips, each a slice of its texture at its own height. A face shows when its edge
    projects left to right; shaded by how squarely it faces you. Missing art: the placeholder's
    colours (front, spine), a dark panel with the name (back), a grey card with the front as its
    label (cartridge).
  * **The shell** (2026-11-28, after the first hardware test: "no visible case on the non-spine
    edge"): each side is the plastic first, then the print inset on it. The insert is 3% of the
    case's height (`CASE_RIM`) short of the plastic at the top, the bottom and the open edge, and
    flush at the spine, which it wraps round; the open side is plastic with a dark seam in the
    middle where the halves meet.
  * **Inside**: the booklet in the lid is the manual's real cover when the game has a manual
    (`manual_cover_start()` at `box_enter()`: the first sheet decoded at ¼ size on a thread, the
    right half of a spread, the left for a Japanese booklet; 240 of the 451 manuals start with a
    spread, back cover and front cover), else a plain booklet with the name. Clips at its corners.

* **Manual reader** (`manual.c`, built 2026-11-28, mockup C7, D8 since the redesign): Read the
  manual in the game's Options, or X in the box view. EmuMovies' manuals are scans: each PDF page
  is a sheet, the cover alone or a two-page spread, and the reader shows one sheet at a time
  ("PAGES 6–7 OF 88"). The top screen: the sheet at the zoom, the view's middle `cx, cy` kept
  inside it. The touchscreen: the whole sheet in a 300×156 panel, the view as an accent box with
  the rest dimmed (dragging in it moves the view: a shortcut), the zoom level at the top right.
  L/R turn the page, held: one after another, landing on its top left (the user, 2026-11-30:
  "make L/R change pages and X/Y zoom in or out"). X zooms in, Y out (Fit, 150%, 200%, 300%,
  400%, up to 1.3× the scan's own size: a spread stops at 300%). START: Options (The first page,
  Fit the page, Back). B back. Zoom carries over to the next sheet.
  * **Moving** (changed after the first hardware test: Up/Down moved but Left/Right turned,
    which was confusing; then the edge-turn gave way to L/R): the D-pad and the Circle Pad only
    move the view, all four ways, 5 screen px a frame.
  * **Zoom files** use the same reader: `.zm` sheets carry a kind (front, back, cartridge), shown
    as "FRONT · 1 OF 3" instead of page numbers; the title says BOX.
  * **Loading**: two 1024×1024 RGB565 textures with 5 mipmap levels (2.7 MB each). A thread one
    step below the main one's priority reads a sheet's JPEG, decodes it with libjpeg-turbo
    straight to RGB565 (fast settings: IFAST DCT, no fancy upsampling, no dithering), halves it
    four times (each pixel the average of four) and tiles every level into the texture the
    current one isn't in, as boxtool tiles (top row first). The main thread starts reads after
    `C3D_FrameBegin` (`pump()`), takes the finished one and flushes it; then it reads ahead the
    next sheet the way you're turning. The overview is drawn from the same texture: the GPU
    picks the small levels (`C3D_TexSetFilterMipmap`). Closing frees the textures after the next
    `C3D_FrameBegin` (`close_manual` in `main.c`), when the GPU is done with them.
  * **Which games have one**: `manual_index()` reads the folder once at start-up and matches
    hashed file names to the games (opening each would search the folder each time).

## Box art

`boxtool` matches each ROM to the EmuMovies sets by name: exact, then the same title from
another release, then another release of the same game under its own title (found by the game
code's first three letters: Trace Memory (USA) is AKDE, Another Code - Two Memories (Europe)
AKDP); `--match` for the rest. Among other releases the ROM's own region comes first, then
(a European ROM) Europe, then **USA, Europe, Japan**, in that order (the user's rule,
2026-11-28: "if the EU version doesn't have a case, it should use the US version, then the JPN
version"; `region_rank`). The same order picks manuals and zoom pictures. Codes are read from the
ROM headers once (`out/cache/codes.json`); `out/cache/<kind>/sources.json` and
`zoom-sources.json` record which picture each conversion came from, so one whose best match
changes is converted again. `/3ds/menu/box/alias.txt` (`<ROM>\t<other ROM>`) still lets the
menu borrow another ROM's case art by hand (`art.c`). It converts each picture to a texture
with the image fitted inside, keeps those in `out/cache/<kind>/` so later runs only convert new
ROMs, and packs the ones for the ROMs it was given into `/3ds/menu/box/<kind>.pak`, with an
index of hashed ROM names:

| Pack | Set | Texture | Each |
|---|---|---|---|
| `front.pak` | Boxes-2D (`--fronts`) | 256×128 RGB565 (a 1121×1000 front → 143×128) | 64 KB |
| `back.pak` | Boxes-Back (`--backs`) | 256×128 RGB565 | 64 KB |
| `spine.pak` | Boxes-Spine (`--spines`) | 32×256 RGB565 (138×1000 → 32×232) | 16 KB |
| `cart.pak` | Game Media-2D (`--carts`) | 128×128 RGBA8 (517×564 → 117×128) | 64 KB |
| `gbacart.pak` | GBA Game Media-2D (`--gbacarts`) | 256×128 RGBA8 (1000×574 → 223×128: GBA cartridges are landscape) | 128 KB |

The menu keeps 48 fronts (the grid shows up to 42) and 3 of each other kind; any pack may be
missing (stand-ins are drawn).

Why one file: the first build had a `.tex` per ROM in one folder (5,493 files). Opening a file
in a FAT folder means searching it entry by entry, so every cover froze the carousel, and
games without art searched the whole folder. Now the menu opens the pack once, looks each game
up in the index at start-up, and a background thread reads a cover with one seek, nearest
first, while the main thread keeps drawing.

```
python tools/boxtool/boxtool.py --roms <SD>/roms/nds --out out/3ds/menu ^
    --fronts "<sets>/Nintendo DS (Boxes-2D)(No-Intro)(EM 3.1).part1.rar" ^
    --spines "<sets>/Nintendo DS (Boxes-Spine)(No-Intro)(EM 3.1).zip"
```

A RAR set works directly but each image is a separate 7-Zip call; for a big run, extract the
set to a folder first and pass the folder (much faster).

Games without art get a card in a colour from their name (3DS titles show their icon on it).

Against No-Intro's DS names (7,168; boxtool only reads ROM names and headers, and never
writes to the ROM folders): 5,493 matched (3,336 exact, 2,157
the same title from another release or region), 1,675 missing, mostly European and Japanese
releases under local titles, multi-packs, kiosk and demo ROMs. Same day, the box view's packs: backs 4,731
(296 MB), spines 5,417 (85 MB), cartridges 4,695 (294 MB); fronts 343 MB. Run boxtool with
`--roms` pointed at only the ROMs on the SD card for smaller packs. LaunchBox or another set can
fill these later, as in SAROO.

#### Manuals

`boxtool --manuals SET` (the Game Manuals sets, extracted or not; PyMuPDF) renders each PDF
page at 1.72 px per point, at most 1024 a side (a spread: 1024×512, small print ~12 px tall),
as a baseline JPEG at quality 80, into `out/cache/manual/<manual name>.man`, then copies it to
`/3ds/menu/box/manual/<letter>/<ROM name>.man` for each ROM it matches (the same matching as the
art; `<letter>` the name's first, so no folder holds thousands: the 3DS can't open files added
late to such a folder, 0xC8A04573, found 2026-12-02 with the zooms).
One file per game, named by the ROM, so you can copy just the ones for your ROMs. Format:
`source/manual.h`. HeartGold (USA): 44 sheets, 88 pages, 6 MB.

Coverage (2026-11-28): the two sets hold 458 PDFs; of No-Intro's 7,168 DS names, 406 match one
exactly and 638 more by title (another region or revision: European HeartGold uses the US
manual). Translated releases have none. First full run: 1,044 files from 451 manuals,
20,086 sheets (35,199 pages), 2.0 GB, none failed.

### Zoom files

`boxtool --zoom` (with `--fronts`, `--backs`, `--carts`): `/3ds/menu/box/zoom/<letter>/<ROM name>.zm`, the
manual format with one sheet per picture: the front and back at up to 1024 px (a DS front
1121×1000 → 1024×913), the cartridge at its own 517×564 on the menu's background colour, JPEG
quality 85. About 400 KB a game. One file per game, named by the ROM. First full run
(2026-11-28): 5,532 files (5,493 fronts, 4,731 backs, 4,695 cartridges), 2.4 GB, none broken.

## The EmuMovies GBA sets (as of 2026-11-30)

Boxes-2D (1,703), Boxes-Back (1,429), Boxes-Spine (1,650), Game Media-2D (1,646 straight-on
cartridge renders, 1000×574 PNG with alpha, two RAR parts: extract them to a folder whose name
says "Game Boy Advance", as boxtool tells a set's system by its name). Packed with the DS sets
(each pack holds both systems): of No-Intro's 3,370 GBA names, fronts 3,112, backs 2,892, spines 3,086,
cartridges 3,137; Game Manuals is about 11 GB to download;
only the manuals of the games given to boxtool would be converted.

## The EmuMovies DS sets (as of 2026-11-28)

Boxes-2D (3,748 fronts, 1121×1000), Boxes-Back (3,083), Boxes-Spine (3,711, 138×1000),
Boxes-Texture (3,764: back, spine, front side by side, 2380×1000, blurrier than the 2D sets: a
fallback only), Game Media-2D (2,995 cartridges, 517×564 PNG with alpha), Logos (2,926 PNG with
alpha), Snaps-Gameplay (3,745, 512×768: both DS screens stacked), Game Manuals (384 PDFs) and
Game Manuals-Japan (74). Names are No-Intro's.

## Building

devkitPro in WSL Ubuntu (installed 2026-11-28). A plain `wget` of devkitPro's install script
gets 403 Forbidden (their server wants its own user agent); download
https://apt.devkitpro.org/install-devkitpro-pacman in a browser instead, then from PowerShell:

```
wsl -d Ubuntu -u root -- bash /mnt/c/<path to>/install-devkitpro-pacman
wsl -d Ubuntu -u root -- dkp-pacman -S 3ds-dev
```

Then, from PowerShell: `wsl -d Ubuntu -- bash /mnt/c/<path to>/3ds-menu/build_wsl.sh` →
`out/3ds/menu/menu.3dsx`. The first build also clones and builds gpSP (`gba/build.sh`, needs
`git` in WSL and the internet once; [gba.md](gba.md)). Copy `out/3ds/menu/` to the SD card's `/3ds/menu/` and start it
from the Homebrew Launcher.

boxtool needs Pillow (`python -m pip install pillow`), PyMuPDF for the manuals (`python -m pip
install pymupdf`) and 7-Zip for the RAR sets. The menu needs devkitPro's libjpeg-turbo:
`wsl -d Ubuntu -u root -- dkp-pacman -S 3ds-libjpeg-turbo`.

## Next

Manuals for translated releases (German, French, Spanish, Italian, Japanese, Korean
HeartGold/SoulSilver and the like): the sets have none; another source could fill them.
Gameplay shots in the grid, logos and snaps in the carousel, profiles with per-player saves, a
CIA build. Real 3D (citro3d) for the turning boxes and the 3D slider. For achievements
([achievements.md](achievements.md), "What it can't do"): a time budget measured on the 3DS,
the ARM9's data cache, a sign in the game when one unlocks, SAROO's Achievements screen.
