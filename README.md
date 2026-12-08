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
      <img alt="remake progress" src="https://img.shields.io/badge/remake_progress-15_of_22_milestones-e0a020?style=for-the-badge">
  <img alt="version" src="https://img.shields.io/badge/version-5.14-cat?style=for-the-badge">
  <img alt="platform" src="https://img.shields.io/badge/platform-Nintendo_Switch-e60012?style=for-the-badge&logo=nintendoswitch&logoColor=white">
  <img alt="720p on stock clocks" src="https://img.shields.io/badge/720p-stock_clocks-3fb950?style=for-the-badge">
  <img alt="engine language" src="https://img.shields.io/badge/engine-C99-00599C?style=for-the-badge&logo=c&logoColor=white">
</p>

## Download

[**Latest release**](https://github.com/Bizzerowasnotavailable/beatbanger-nx/releases/latest) —
`beatbanger-nx.nro` plus `SHA256SUMS`.

1. Copy `beatbanger-nx.nro` to `sdmc:/switch/beatbanger-nx.nro` on your SD card.
2. Put **your own** Beat Banger files in `sdmc:/switch/beatbanger/` (shape below).
3. Launch it from the homebrew menu.

> **Pre-release.** Verified in the Eden Switch emulator, **not on hardware** yet.
> The download contains no game data, no music and no level art: bring your own
> copy of Beat Banger. The only artwork is the credited home menu icon (see
> Legal). Verify the download with `sha256sum -c SHA256SUMS`.

A from-scratch remake of *Beat Banger* for the Nintendo Switch. Nothing is ported
from the original binary: the game is rebuilt as a native application in portable
C99 (with a Rust tooling path planned), SDL2 on the front end, rendering at 720p
on stock clocks. It does not ship the Godot runtime and it does not ship the
game's data files — only the level content it reads from your copy. The home
menu icon is the single piece of Beat Banger artwork here; it is credited and
kept outside the MIT license (see Legal).

**You must own Beat Banger to play this.** This repository contains code plus
that one icon. No game data, music or levels.

## What this is

Beat Banger is a Godot 4 rhythm game whose menus, note lanes, HUD and shaders
live inside its own Godot export. This project does not run or unpack that
export: the game is recreated from scratch, with portable C99 for the rules,
SDL2 for the screen and input, and your install on the SD card for the content.

* finds your install on the SD card on its own: drag and drop is enough
* reads charts, level metadata and song references from **your** copy
* optionally checks the data byte for byte (SHA-256 manifest) when you staged it
* runs a native 4-lane rhythm loop with judgement, combo, score and health
* plays the level's song from your copy, loops it when the chart outlasts the
  track, and mixes a hit click on every judged note
* plays the install's own menu loop from `_common/cutscene` between runs
* plays the level's pre and post photo cutscenes: the panels, dialogue and
  audio listed in `cutscene/pre/script.cfg` and `cutscene/post/script.cfg`
* shows a retail-style victory screen after a cleared song: pitch-black
  background, score, five stars and the notes/combo/accuracy board, with CONTINUE
  leading into the post-song story and RETRY LEVEL reloading the chart
* draws the level's animation sheets from `keyframes.cfg` (camera keys, loop
  timing, sheet grids) over the play field
* runs on four hearts: four missed notes end the run, and `+` pauses and
  resumes without dropping the song clock
* boots as a homebrew `.nro` from the SD card, at 720p, on stock clocks, with
  a home menu icon and a version that matches the app

This is a **reimplementation, not a port**. The aim is a native feel that plays
like the original, not a byte-for-byte reproduction: layout, timing and
presentation are our own and are tuned by playing the real game. Behaviour that
can be read out of your data (`notes.cfg`, `keyframes.cfg`, `settings.cfg`) is
followed exactly; anything hard-coded inside the original's Godot scenes is
matched by observation.

Status: pre-alpha. The engine, staging tooling, build path, song playback,
menu music, sprite loops, title/level/difficulty/options screens, lives, pause,
miss feedback, per-level splash, photo cutscenes, the retail-style victory
screen, global (S)EXP rank and results grade work; options and rank are written
to a plain text file and survive a reboot. Background layers, post-processing and the remaining menu
screens (extras, shop) are next. See [JOURNEY.md](JOURNEY.md) for what works,
what is in progress, and what is explicitly out of scope.

## Roadmap

Progress across 22 milestones:

```
████████████████████░░░░░░░░░░  68%   (15 of 22 milestones)
```

| # | Milestone | State |
|---|-----------|:-----:|
| 1 | Repository, staging tool, first `.nro` | ✅ done |
| 2 | Portable C99 engine core: config, charts, judgement, scoring | ✅ done |
| 3 | Install discovery and integrity modes (drag and drop, SHA-256 manifest) | ✅ done |
| 4 | Scoped discovery and first data boot with 12 levels | ✅ done |
| 5 | OGG playback on the chart clock, hit SFX | ✅ done |
| 6 | Sprite and background rendering from your data | ✅ done |
| 7 | Grading screen, difficulty handling | ✅ done |
| 8 | Pause menu with 3-2-1 resume countdown | ✅ done |
| 9 | Menu parity: settings, level select, pause | ✅ done |
| 10 | Volume tabs (L/R), coming-soon marking | ✅ done |
| 11 | Extras menu | 🔲 not started |
| 12 | Shop | 🔲 not started |
| 13 | Mod support | 🔲 not started |
| 14 | Splash screens | ✅ done |
| 15 | Complete main menu | 🔲 not started |
| 16 | Correct main menu music | 🔲 not started |
| 17 | Cutscene implementation (menu loop, pre/post photo panels) | ✅ done |
| 18 | Fix climax audio (Vorbis sync with `.ogv` video) | ✅ done |
| 19 | Ranks | ✅ done |
| 20 | Track unlocks | 🔲 not started |
| 21 | Settings saved on a file | ✅ done |
| 22 | Sectioned settings overlay (audio/gameplay/controls/dev/toys) | ✅ done |
| 23 | Miss taunts and blink transitions between acts/climax | ✅ done |
| 24 | Sequential level unlocks with DEV unlock shortcuts | ✅ done |
| 22 | Real hardware boot test | 🔲 not started |

Detailed notes, bug lists and boot logs live in [JOURNEY.md](JOURNEY.md).

## Legal

* This repository contains **no game data**: no charts, songs, level art,
  private keys, API keys, virtual environments or build outputs. The one
  exception is the home menu icon, a 256x256 crop of the Beat Banger grid logo
  from SteamGridDB, included by the project owner as fair use; it is not part
  of the MIT license and the full-resolution source is not redistributed.
* You must supply your own legally acquired copy of Beat Banger. The staging
  tool copies files out of your installation into a folder on your SD card that
  the `.nro` reads at runtime.
* Do not redistribute the staged game data. Do not commit it. `.gitignore`
  already refuses it.
* Beat Banger is the property of its authors (Bunfan). This project is
  unaffiliated fan work.

## Requirements

* A Nintendo Switch with homebrew support (Atmosphère)
* Your own Beat Banger installation (the `data/` folder is what matters; the
  774 MB `beatbanger.exe` and the DLLs do not need to be copied)
* For building: [devkitPro](https://devkitpro.org/) with `devkitA64`, `libnx`
  and the Switch portlibs (SDL2), plus Python 3.10+ for the staging tool

## Game files on the SD card

Drag and drop into **one folder**:

```
sdmc:/switch/beatbanger/
```

That is the only place the NRO looks. It never walks the rest of the card, so a
large SD card costs nothing at boot. Accepted shapes inside it, no deeper
search than this:

```
switch/beatbanger/data/                              <- data folder directly
switch/beatbanger/Beat Banger/data/                  <- whole game folder
switch/beatbanger/game/data/                         <- renamed folder
switch/beatbanger/<pack>/<level>/config/notes.cfg    <- bare data copy
```

The boot log is written next to the NRO folder at
`sdmc:/switch/beatbanger-nx.log` and lists every path that was probed.

Settings and rank progress live in one plain text file next to it:

```
sdmc:/switch/beatbanger-nx.txt
```

```ini
exp=250
note_scroll=1
botplay=0
skip_ending=0
skip_cutscenes=0
master_volume=100
music_volume=100
sfx_volume=100
voice_volume=100
bind_lane0=1
bind_lane1=0
bind_lane2=2
bind_lane3=3
bind_pause=6
unlocked_levels=1
```

It is read at boot and rewritten whenever an option changes or a run awards
EXP, so scroll mode, botplay, the ending skip, the cutscene skip, the four
volume buses, the button bindings and your rank survive a reboot. Bindings are
SDL controller button numbers (`bind_lane0..3`, `bind_pause`); the settings
screen's CONTROLS tab rewrites them when you press a new button.
`unlocked_levels` is how many levels are open from the start of the retail
order. A fresh file is `1` (first Cathy only); clearing a level opens the next
one, and the DEV tab can open through a chosen level, a whole chapter, or all
levels.
Delete the file to reset everything; `beatbanger-nx.progress` from older builds
is migrated once and then left alone.

Three integrity modes at boot:

| Mode | When | What you see |
|------|------|--------------|
| Verified | a `manifest.json` from `bbforge stage` is present and every hash matches | `VERIFIED - N FILES` |
| Unverified | plain drag and drop, structure checks pass (configs parse, song starts with `OggS`) | `UNVERIFIED - YOUR FILES` |
| Failed | nothing usable found | the list of paths that were probed |

Prefer the verified path? Stage with `bbforge` and copy the `switch/` folder it
produces instead. Both layouts keep working.

## Building

The build system is cross platform: a Python CLI (`tools/bbforge.py`, stdlib
only) drives `make` from devkitPro. There are no PowerShell or shell scripts.

```sh
python tools/bbforge.py doctor                       # check the toolchain
python tools/bbforge.py detect                       # list levels in your copy
python tools/bbforge.py build                        # dist/beatbanger-nx.nro
python tools/bbforge.py parity                       # Rust parser vs the reference loader

# optional: hash-verified staging instead of drag and drop
python tools/bbforge.py stage  --game "path/to/Beat Banger" --out sd
python tools/bbforge.py verify --root sd
```

Copy `beatbanger-nx.nro` to `sdmc:/switch/`, put your game data in
`sdmc:/switch/beatbanger/` as the section above says, then launch it from the
homebrew menu.

## Layout

```
tools/     cross-platform Python staging / verification / build driver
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
