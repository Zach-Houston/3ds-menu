# Users (profiles)

Built 2026-11-29, for SAROO's user functionality: "it will separate saves + play history +
achievements". SAROO's design is the model (SAROO-custom's `devdocs/menu/profiles.md`).

## What each user has

| | Where | |
|---|---|---|
| Play history | `plays.txt`: `<key>\t<count>\t<Unix time>` | started from the menu; no play time (the menu is closed while a game runs) |
| Favourites | `favorites.txt`: a key a line | the star on the carousel's and grid's touchscreen |
| Achievements | `ra/unlocks.txt` | as before ([achievements.md](achievements.md)); the unlocks go to whoever started the game; a GBA game's straight into the player's file as they happen |
| DS saves | `saves/<ROM>.sav` while someone else's is live | see below |
| GBA saves | `gba/<ROM>.sav` | always each user's own: the menu runs GBA games itself ([gba.md](gba.md)), so nothing moves between users. u0's first play of a game reads another emulator's `<ROM>.sav` beside the ROM if the menu has none yet (only read); other users start fresh |

A game's key: the ROM's name (DS), `tid:<title id>` (3DS). **u0**, the first admin, keeps these in
`/3ds/menu/` itself (so the files from before profiles are u0's, `ra/unlocks.txt` included); every
other user in `/3ds/menu/users/<id>/`. **3DS saves stay shared**: they live in the system's save
data, and keeping one per user would mean backing them up and restoring them on every switch
(Checkpoint's job), too easy to get wrong.

## Files

* `/3ds/menu/users.txt`: a user a line, `<id>\t<admin 0|1>\t<passcode hash in hex, or ->\t<picture,
  or ->\t<name>` (a line of the first build's four fields reads too).
  None: one admin, "Player" (u0), and no "Who's playing?". Ids `u0`, `u1`...; a removed user's id
  isn't reused while their folder is on the card.
* `/3ds/menu/state.txt`: the menu's state, `key=value` (`users.c`'s neighbour `library.c`): `user`
  (the one playing, or who started the last game), `resume` (1: the menu was left for a game),
  `screen` (0 carousel, 1 grid), `platform`, and per system (`ds.`, `3ds.`) `page`, `sort`,
  `region`, `lang`, `game`; `ach.sort` for the achievements view.
* `/3ds/menu/save_owners.txt`: whose a DS game's live save is, `<ROM>\t<id>` (no line: u0's).

## DS saves (`launch.c` `user_saves()`)

TWiLight Menu++ keeps one save per ROM, `<the ROM's folder>/saves/<ROM>.sav` (seen on the card:
`/roms/nds/saves/`). That one is **live**: it belongs to whoever started the game last. Before a DS
game starts from the menu:

1. a live save that isn't the player's is renamed into its owner's folder
   (`/3ds/menu/saves/` for u0, `/3ds/menu/users/<id>/saves/`);
2. the player's own, if they have one waiting there, is renamed to the live place;
3. the player becomes the owner.

Only renames on the card, never a copy or a delete. If anything is in the way (a file already in
the owner's folder), the start stops with nothing moved and the status line says so. A game started
from TWiLight itself (HOME → TWiLight) uses whatever save is live: the last player's. With one user
nothing ever moves.

## Screens (`userscr.c`; the redesign's D9 to D11, 2026-11-29)

The user's ask: "top screen should be a carousel of the users, bottom screen should have info".

* **Who's playing?** is the first screen (the user: "choosing your user should be the first
  screen, right?"): at start-up with two or more users (except straight after a game: then the
  same user carries on in that game's list), and B on the home screen (the screen before it).
  There is no separate Users screen: everything about users is here. The users as a carousel of
  their pictures on the top screen (Left/Right; the one playing marked PLAYING once someone is),
  the name under the chosen one. The touchscreen: their picture, name, admin and passcode, their
  achievements, games played (the last one and when), favourites. A "That's me" (their passcode
  first, if they have one; the system keyboard, numbers, hidden) goes to the home screen. B back
  home as the same user (not at start-up). START: the chosen user's Options (D10): Play as,
  Change picture, Rename, Set / Clear the passcode (an admin, or the user themself), Make an
  admin / No longer an admin, Remove (an admin; not u0, not the one playing; asked again; their
  files stay on the card), New user (an admin; 8 at most), Back. At start-up nobody is playing
  yet, so an Options action is done as the chosen user: they sign in first (their passcode).
* With one user the menu starts on the home screen; B there reaches "Who's playing?" to add more.
* **Change picture** (D11): the pictures in `/3ds/menu/users/pictures/` six to a row on the top
  screen; the chosen one large on the touchscreen with its name. A uses it, X: no picture, B
  cancels.
* **Your profile** (`profile.c`, the canvas's H1–H3, 2026-11-30; the user: "pressing up should
  allow you to select your user and go into a user screen showing your stats / achievements /
  options"). On the home screen Up moves the highlight to the one playing at the top left (the
  tiles dim; Down, Left or Right go back) and the touchscreen tells about them: points,
  achievements, completion, their latest unlock, their last game. A opens the profile: their
  picture, name, points and four figures (unlocked, games, beaten, mastered), then a list on
  three pages, L/R: **Recent** (every unlock on every system, newest first, the latest 1,000:
  badge, title, game, when, points), **Games** (every game with an unlock, the latest first: box,
  progress, gold when mastered, silver when beaten) and **Systems** (each one's share). The
  touchscreen: the chosen entry in full. A the game's achievements view (B comes back), X plays
  it (Games), START Options: the game's achievements, Play, Change picture (the D11 picker,
  through "Who's playing?"), Rename, Set / Remove the passcode, Switch user, Back home. Read from
  the user's `ra/unlocks.txt`, each game's set `.txt` (titles) and `.bdg` (badges, 12 kept), when
  the profile opens and after a game. An unlock of a game not on the card shows with its ROM's
  name and "not on the card".

## Pictures

`tools/avatartool/avatartool.py picture.png [more...]` (as SAROO's avatartool) crops each picture
to its middle square, shrinks it to 64×64 and writes `out/3ds/menu/users/pictures/<name>.tex`
(boxtool's `.tex`, RGB565; a transparent background becomes the menu's button colour). Copy the
folder to the SD card. `users.txt` keeps each user's picture by name (its fourth field); none, or
the file gone: a rounded square in a colour from their name with their initial (`pictures.c`).
A Mii can't be used: homebrew has no way to draw one.

## Not copied from SAROO (yet)

* "Admins only" games.
* Play time: the 3DS menu isn't running while a game plays.
