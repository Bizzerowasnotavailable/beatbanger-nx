<p align="center">
  <img src="brother.jpg" width="180" alt="Beat Banger NX">
</p>

<p align="center">
  <img src="banner.jpg" width="100%" alt="Beat Banger NX">
</p>

<h1 align="center">Beat Banger NX</h1>

<p align="center">
  A native Nintendo Switch remake of <em>Beat Banger</em>, written in C99 with SDL2.
</p>

<p align="center">
  <a href="https://github.com/Bizzerowasnotavailable/beatbanger-nx/stargazers">
    <img alt="GitHub stars" src="https://img.shields.io/github/stars/Bizzerowasnotavailable/beatbanger-nx?style=flat-square&logo=github&color=e0a020">
  </a>
  <img alt="version" src="https://img.shields.io/badge/version-7.7.0-e0a020?style=flat-square">
  <img alt="platform" src="https://img.shields.io/badge/platform-Nintendo%20Switch-e60012?style=flat-square">
  <img alt="language" src="https://img.shields.io/badge/language-C99-00599C?style=flat-square">
</p>

---

Beat Banger NX rebuilds the game rules, menus and renderer from scratch. Charts,
metadata, songs, artwork, cutscenes and videos are read from your own Beat Banger
installation. Nothing is extracted from or ported out of the original executable.

> **You must own Beat Banger to use this.** The download contains no game data,
> music or level art.

## Download

Grab the latest `beatbanger-nx.nro` and `SHA256SUMS` from the
[releases page](https://github.com/Bizzerowasnotavailable/beatbanger-nx/releases/latest).

1. Copy `beatbanger-nx.nro` to `sdmc:/switch/beatbanger-nx.nro`.
2. Put your own Beat Banger files in `sdmc:/switch/beatbanger/`.
3. Launch it from the homebrew menu.

The NRO has been run on real Switch hardware from the homebrew menu.

Verify the download with:

```sh
sha256sum -c SHA256SUMS
```

## Highlights

- Native four-lane rhythm loop with judgement, combo, score, accuracy and four lives.
- A short lead-in before every song, so the first note is never on the downbeat.
- Audio offset in 10 ms steps, for TVs and speakers that play the sound late.
- Difficulty modifiers: note speed, no HUD and no beat bar.
- Chart-clock-locked OGG playback, hit SFX and a menu loop from your install.
- Sprite sheets, camera keys and layered backgrounds driven by `keyframes.cfg`.
- Pre and post photo cutscenes with panels, dialogue and mixed audio.
- Climax cutscenes decoded on a worker, with a frame queue for smooth playback.
- Loading starts at the splash, with real song, sheet and voice progress and the
  level art until the first animation frame is ready.
- Voice clips decode on a worker, so note moans do not stall the chart clock.
- Atomic settings saves, and DEV > LOGGING sets OFF, ON or DEBUG.
- Retail-style victory screen, `LEVEL FAILED` screen and sequential level unlocks.
- Pause menu with a 3-2-1 resume countdown and a sectioned settings overlay.
- Text achievements with persisted unlocks and an on-screen unlock popup.
- Streamer mode hides gameplay art and climax videos while keeping the note HUD.
- Mod support for Beat Banger 2.x packs and legacy 1.x `chart.cfg` packs.

## Game files on the SD card

The NRO looks in exactly one place:

```text
sdmc:/switch/beatbanger/
```

Accepted layouts inside it:

```text
switch/beatbanger/data/                              <- data folder directly
switch/beatbanger/Beat Banger/data/                  <- whole game folder
switch/beatbanger/game/data/                         <- renamed folder
switch/beatbanger/<pack>/<level>/config/notes.cfg    <- bare data copy
```

The boot log is written to `sdmc:/switch/beatbanger-nx.log` and lists every path
that was probed.

Settings, unlock progress, achievements and rank live in
`sdmc:/switch/beatbanger-nx.txt`. The file is rewritten whenever something
changes; delete it to reset everything.

## Mods

Extract Beat Banger 2.x mod packs here:

```text
sdmc:/switch/beatbanger/mods/<mod name>/
```

A pack normally contains `act.cfg` and one or more level folders such as
`default/config/notes.cfg`. Open `MODS` from the main menu to browse them.

- Mod levels are always unlocked and do not affect retail progression.
- Mods can use charts, songs, voice banks, sprite sheets, backgrounds,
  shutter/climax audio, cutscenes and `.ogv` videos.
- Extra level folders inside a pack are picked up automatically.
- Legacy 1.x packs with a top-level `chart.cfg` and `song.ogg` are read.
- No mod content is bundled with this project.

## Achievements

The main-menu `ACHIEVEMENTS` screen lists the retail achievement set as text,
with unlock state saved to the settings file.

- Unlock popups appear over gameplay, results and menus.
- Perfect clears track the five named retail levels plus 5/10-level totals.
- BOTPLAY runs count, which makes DEV testing practical.
- Three Jasmine-honk achievements, `Eyes Up Here` and `SixtyNine` remain locked
  until their underlying gallery, console and toy systems exist.

## Progression

**30 of 33 milestones complete (91%).** The remaining rows are optional retail
shell screens, not missing gameplay.

```text
███████████████████████░░  91%   (30 of 33 milestones)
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
| 25 | Real hardware boot test | ✅ done |
| 26 | Audio offset in 10 ms steps | ✅ done |
| 27 | Difficulty modifiers: note speed, NO HUD, NO BEAT BAR | ✅ done |
| 28 | Async voice banks for note-triggered moans | ✅ done |
| 29 | Climax video frame worker with a four-frame queue | ✅ done |
| 30 | Atomic settings save (temp file and rename) | ✅ done |
| 31 | Legacy 1.x mod packs (`chart.cfg` and `song.ogg`) | ✅ done |
| 32 | Device log levels (OFF / ON / DEBUG) | ✅ done |
| 33 | Functional loading screen with real progress and level art | ✅ done |

Detailed notes and boot logs live in [JOURNEY.md](JOURNEY.md).

## Building

Requirements: [devkitPro](https://devkitpro.org/) with `devkitA64`, `libnx` and
the Switch portlibs (SDL2), plus Python 3.10+.

```sh
python tools/bbforge.py doctor                       # check the toolchain
python tools/bbforge.py detect                       # list levels in your copy
python tools/bbforge.py build                        # dist/beatbanger-nx.nro

# optional: hash-verified staging instead of drag and drop
python tools/bbforge.py stage  --game "path/to/Beat Banger" --out sd
python tools/bbforge.py verify --root sd
```

## Layout

```text
tools/     Python staging, verification and build driver
engine/    portable C99 game core, with no platform or graphics dependency
nro/       libnx + SDL2 Switch entry point
```

## Credits

- Beat Banger by Bunfan
- libnx (MIT), devkitPro toolchain, SDL2 (zlib)
- Vorbis decoding by stb_vorbis (public domain)
- TrueType rasterising by stb_truetype (public domain)
- Roboto Bold, subset to ASCII, Apache License 2.0 (see `FONT-LICENSE.txt`)
- This repository's own code: MIT, see [LICENSE](LICENSE)

## Legal

- This repository contains no game data: no charts, songs, level art, private
  keys, API keys, virtual environments or build outputs.
- The one exception is the home menu icon, a 256x256 crop of the Beat Banger
  grid logo from SteamGridDB, included by the project owner as fair use. It is
  not covered by the MIT license, and the full-resolution source is not
  redistributed.
- Do not redistribute staged game data. `.gitignore` refuses it.
- Beat Banger is the property of its authors. This project is unaffiliated fan
  work.
