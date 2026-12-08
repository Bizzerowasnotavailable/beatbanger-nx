<p align="center">
  <img src="brother.jpg" width="200" alt="brother.jpg">
</p>

<p align="center">
  <img src="banner.jpg" width="100%" alt="Beat Banger NX">
</p>

<h1 align="center">Beat Banger NX</h1>

<p align="center">
  <a href="https://github.com/Bizzerowasnotavailable/beatbanger-nx/stargazers">
    <img alt="GitHub stars" src="https://img.shields.io/github/stars/Bizzerowasnotavailable/beatbanger-nx?style=for-the-badge&logo=github&color=e0a020">
  </a>
  <img alt="status" src="https://img.shields.io/badge/status-stable-3fb950?style=for-the-badge">
  <img alt="version" src="https://img.shields.io/badge/version-7.2.2-cat?style=for-the-badge">
  <img alt="platform" src="https://img.shields.io/badge/platform-Nintendo_Switch-e60012?style=for-the-badge&logo=nintendoswitch&logoColor=white">
  <img alt="engine language" src="https://img.shields.io/badge/engine-C99-00599C?style=for-the-badge&logo=c&logoColor=white">
</p>

## Download

[**Latest release**](https://github.com/Bizzerowasnotavailable/beatbanger-nx/releases/latest) —
`beatbanger-nx.nro` plus `SHA256SUMS`. Stable and playable end to end.

1. Copy `beatbanger-nx.nro` to `sdmc:/switch/beatbanger-nx.nro`.
2. Put **your own** Beat Banger files in `sdmc:/switch/beatbanger/`.
3. Launch it from the homebrew menu.

The download contains no game data, music or level art. Bring your own copy of
Beat Banger. Verify the download with `sha256sum -c SHA256SUMS`.

A from-scratch remake of *Beat Banger* for the Nintendo Switch, written in
portable C99 with an SDL2 front end. Nothing is ported from the original binary:
charts, metadata, songs, art and cutscenes are read from your install, and the
game rules, menus and rendering are rebuilt natively.

**You must own Beat Banger to play this.**

## Features

* Finds your install on the SD card automatically; drag and drop is enough.
* **Mod support:** reads Beat Banger 2.x mod packs from `sdmc:/switch/beatbanger/mods/` through the main-menu `MODS` browser.
* Mod charts, songs, voice banks, sprites, backgrounds, cutscenes and videos use the same native engine as retail levels.
* Modern mods open immediately; story progression still unlocks retail levels.
* Lookahead video decoding keeps 24 fps mod climax videos smooth.
* Title logo pulses on the same 110 BPM beat as the level carousel.
* Reads charts, level metadata and songs from **your** copy.
* Native 4-lane rhythm loop with judgement, combo, score, accuracy and four lives.
* OGG playback locked to the chart clock, hit clicks, and a menu loop from the install.
* Per-level shutter on every blink, plus the level's climax audio during the ending cutscene.
* Chart `trigger_voice` notes pull their lick/suck/moan clips from the level's `voice_bank`.
* Base-pack SFX for menu move/confirm, game over and level start.
* Level animation sheets, camera keys and background layers from `keyframes.cfg`.
* Pre and post photo cutscenes with panels, dialogue and mixed audio.
* Retail-style victory screen (score, stars, notes/combo/accuracy) with D-pad-selectable CONTINUE and RETRY LEVEL buttons, plus a `LEVEL FAILED` game-over screen.
* Miss taunts, act-transition blinks, pause with 3-2-1 resume, per-level splash with a bottom-left loading bar.
* Sequential level unlocks: only the first Cathy is open on a fresh save; clearing a level opens the next.
* Text-based achievements browser with 15 tracked achievements and persisted unlock state.
* Settings overlay with AUDIO, GAMEPLAY, CONTROLS, DEV and TOYS sections.
  Volumes apply live; controller bindings save immediately; DEV can unlock every level or enable STREAMER MODE, which hides gameplay art and climax videos while keeping the note HUD.
* Global (S)EXP ranks and progress persist on the SD card.

## Progression

Core game complete: **21 of 25 milestones**. Remaining rows are optional retail
shell screens and hardware validation, not missing gameplay.

```
█████████████████████░░░░  84%   (21 of 25 milestones)
```

| # | Milestone | State |
|---|-----------|:-----:|
| 1 | Repository, staging tool, first `.nro` | ✅ done |
| 2 | Portable C99 engine core: config, charts, judgement, scoring | ✅ done |
| 3 | Install discovery and integrity modes (drag and drop, SHA-256 manifest) | ✅ done |
| 4 | Scoped discovery and data boot | ✅ done |
| 5 | OGG playback on the chart clock, hit SFX | ✅ done |
| 6 | Sprite sheets, camera keys and background layers | ✅ done |
| 7 | Difficulty screen and chart handling | ✅ done |
| 8 | Core play loop: judgement, combo, score, accuracy, four lives | ✅ done |
| 9 | Pause menu with 3-2-1 resume countdown | ✅ done |
| 10 | Level select carousel, volume tabs, coming-soon cards | ✅ done |
| 11 | Per-level splash screens | ✅ done |
| 12 | Pre/post photo cutscenes with dialogue and audio | ✅ done |
| 13 | Climax video/audio handover | ✅ done |
| 14 | Victory and `LEVEL FAILED` screens | ✅ done |
| 15 | Global (S)EXP ranks | ✅ done |
| 16 | Settings, rank and unlocks saved to a file | ✅ done |
| 17 | Sectioned settings overlay (audio/gameplay/controls/dev/toys) | ✅ done |
| 18 | Sequential level unlocks with DEV unlock-all | ✅ done |
| 19 | Miss taunts and act/climax blink transitions | ✅ done |
| 20 | Extras hub screen | 🔲 not started |
| 21 | Shop | 🔲 not started |
| 22 | Mod support (2.x mod packs, MODS tab) | ✅ done |
| 23 | Achievements screen | ✅ done |
| 24 | Complete main menu (all entries enabled) | 🔲 not started |
| 25 | Real hardware boot test | 🔲 not started |

Detailed notes and boot logs live in [JOURNEY.md](JOURNEY.md).

## Requirements

* A Nintendo Switch with homebrew support (Atmosphère).
* Your own Beat Banger installation (the `data/` folder is what matters; the
  game executable and DLLs are not needed).
* To build: [devkitPro](https://devkitpro.org/) with `devkitA64`, `libnx` and
  the Switch portlibs (SDL2), plus Python 3.10+.

## Game files on the SD card

Put the data in exactly one folder:

```
sdmc:/switch/beatbanger/
```

The NRO looks there and nowhere else. Accepted shapes inside it:

```
switch/beatbanger/data/                              <- data folder directly
switch/beatbanger/Beat Banger/data/                  <- whole game folder
switch/beatbanger/game/data/                         <- renamed folder
switch/beatbanger/<pack>/<level>/config/notes.cfg    <- bare data copy
```

## Mods

Beat Banger **2.x mod packs** are supported. Put each extracted pack at:

```
sdmc:/switch/beatbanger/mods/<mod name>/
```

The pack normally contains `act.cfg` and a level folder such as
`default/config/notes.cfg`. Open `MODS` from the main menu. Every detected mod
level is listed with its thumbnail, title, character, chart count and note
count. Mods are always unlocked and do not affect retail progression.

Mods use the normal engine: charts, songs, `trigger_voice` banks, sprite sheets,
backgrounds, shutter/climax audio, cutscenes and `.ogv` videos. Extra level
folders inside one mod pack are picked up too.

Legacy mods with a top-level `chart.cfg` (for example old 1.x packs) are not
read yet. This project ships no mod content; install your own mods.

The boot log is written to `sdmc:/switch/beatbanger-nx.log` and lists the paths
that were probed.

Settings, unlock progress and rank live in `sdmc:/switch/beatbanger-nx.txt`. It
is rewritten whenever something changes; delete it to reset everything.

## Building

A Python CLI drives `make` from devkitPro. There are no PowerShell or shell
scripts.

```sh
python tools/bbforge.py doctor                       # check the toolchain
python tools/bbforge.py detect                       # list levels in your copy
python tools/bbforge.py build                        # dist/beatbanger-nx.nro

# optional: hash-verified staging instead of drag and drop
python tools/bbforge.py stage  --game "path/to/Beat Banger" --out sd
python tools/bbforge.py verify --root sd
```

Copy `beatbanger-nx.nro` to `sdmc:/switch/`, put your game data in
`sdmc:/switch/beatbanger/`, then launch it from the homebrew menu.

## Layout

```
tools/     Python staging / verification / build driver
engine/    portable C99 game core (no platform code, no graphics dependency)
nro/       libnx + SDL2 Switch entry point
```

## Credits

* Beat Banger by Bunfan
* libnx (MIT), devkitPro toolchain, SDL2 (zlib)
* Vorbis decoding by stb_vorbis (public domain)
* TrueType rasterising by stb_truetype (public domain)
* Roboto Bold, subset to ASCII, Apache License 2.0 (see `FONT-LICENSE.txt`)
* This repository's own code: MIT, see [LICENSE](LICENSE)

## Legal

* This repository contains **no game data**: no charts, songs, level art,
  private keys, API keys, virtual environments or build outputs. The one
  exception is the home menu icon, a 256x256 crop of the Beat Banger grid logo
  from SteamGridDB, included by the project owner as fair use; it is not part
  of the MIT license and the full-resolution source is not redistributed.
* You must supply your own legally acquired copy of Beat Banger.
* Do not redistribute staged game data. Do not commit it; `.gitignore` refuses it.

* Beat Banger is the property of its authors (Bunfan). This project is
  unaffiliated fan work.
