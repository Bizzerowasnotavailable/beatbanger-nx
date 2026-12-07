![brother.jpg](brother.jpg)
![banner.jpg](banner.jpg)

# Beat Banger NX

A native, static recompilation-style port of *Beat Banger* for the Nintendo Switch.
The game logic is reimplemented from scratch in portable C99 (with a Rust tooling
path planned) and renders at 720p on stock clocks. It does not ship the Godot
runtime and it does not ship a single byte of the game's assets.

**You must own Beat Banger to play this.** This repository contains code only.
No game files, no music, no art, no keys.

## What this is

Beat Banger is a Godot 4 rhythm game. Instead of emulating or embedding the Godot
engine, this project reimplements the parts of the game that matter as a native
Nintendo Switch application:

* reads charts, level metadata and song references from **your** copy
* verifies the staged data byte for byte (SHA-256 manifest) before booting
* runs a native 4-lane rhythm loop with judgement, combo, score and health
* boots as a homebrew `.nro` from the SD card, at 720p, on stock clocks

Status: pre-alpha. The engine, staging tooling and build path work; audio
playback and the original sprite presentation are next. It is not a 1:1 clone
of the original renderer. See [JOURNEY.md](JOURNEY.md) for what works, what is
in progress, and what is explicitly out of scope.

## Legal

* This repository contains **no copyrighted material**: no game assets, no
  private keys, no API keys, no virtual environments, no build outputs.
* You must supply your own legally acquired copy of Beat Banger. The staging
  tool copies files out of your installation into a folder on your SD card that
  the `.nro` reads at runtime.
* Do not redistribute the staged game data. Do not commit it. `.gitignore`
  already refuses it.
* Beat Banger is the property of its authors (Bunfan). This project is
  unaffiliated fan work.

## Requirements

* A Nintendo Switch with homebrew support (Atmosphère)
* Your own Beat Banger installation (`beatbanger.exe` and the `data/` folder)
* For building: [devkitPro](https://devkitpro.org/) with `devkitA64`, `libnx`
  and the Switch portlibs (SDL2), plus Python 3.10+ for the staging tool

## Building

The build system is cross platform: a Python CLI (`tools/bbforge.py`, stdlib
only) drives `make` from devkitPro. There are no PowerShell or shell scripts.

```sh
python tools/bbforge.py doctor                       # check the toolchain
python tools/bbforge.py detect                       # list levels in your copy
python tools/bbforge.py stage  --game "path/to/Beat Banger" --out sd
python tools/bbforge.py verify --root sd
python tools/bbforge.py build                        # dist/beatbanger-nx.nro
```

Copy `beatbanger-nx.nro` and the staged `switch/beatbanger/` folder to your SD
card, then launch it from the homebrew menu.

## Layout

```
tools/     cross-platform Python staging / verification / build driver
engine/    portable C99 game core (no platform code, no graphics dependency)
nro/       libnx + SDL2 Switch entry point
```

## Credits

* Beat Banger by Bunfan
* libnx, devkitPro, SDL2
* Vorbis decoding by stb_vorbis (public domain)
