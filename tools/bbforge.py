#!/usr/bin/env python3
"""bbforge - cross platform staging / verification / build CLI for Beat Banger NX.

Standard library only. No shell scripts, no PowerShell: this file is the build
front end on Windows, Linux and macOS.

It never downloads, ships or embeds game content. Every command that touches
game data reads it from a Beat Banger installation that you already own and
copies it to a staging folder on your own storage.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import time
from dataclasses import dataclass, field
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
MANIFEST_NAME = "manifest.json"
FORMAT_VERSION = 1
TOOL_VERSION = "0.1.0"
SD_PREFIX = Path("switch") / "beatbanger"

ENGINE_MARKER = re.compile(rb"Godot Engine v[0-9][0-9A-Za-z.\-]*")
CFG_SECTION = re.compile(r"^\s*\[([^\]]+)\]\s*$")


# --------------------------------------------------------------------------
# tolerant config parser for the game's .cfg dialect
# --------------------------------------------------------------------------

class CfgError(ValueError):
    pass


class Colors:
    pass


def _strip_comments(text: str) -> str:
    out = []
    i, n = 0, len(text)
    quote = ""
    while i < n:
        c = text[i]
        if quote:
            out.append(c)
            if c == "\\" and i + 1 < n:
                out.append(text[i + 1])
                i += 2
                continue
            if c == quote:
                quote = ""
            i += 1
            continue
        if c in "\"'":
            quote = c
            out.append(c)
            i += 1
            continue
        if c == ";":
            while i < n and text[i] not in "\r\n":
                i += 1
            continue
        out.append(c)
        i += 1
    return "".join(out)


_TOKEN_RE = re.compile(
    r"""
    (?P<ws>\s+)
  | (?P<str>"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*')
  | (?P<num>-?(?:\d+\.\d*|\.\d+|\d+)(?:[eE][-+]?\d+)?)
  | (?P<ident>[A-Za-z_][A-Za-z0-9_]*)
  | (?P<punct>[{}\[\],:=()])
    """,
    re.VERBOSE,
)


def _tokenize(text: str):
    tokens = []
    for m in _TOKEN_RE.finditer(text):
        kind = m.lastgroup
        if kind == "ws":
            continue
        tokens.append((kind, m.group()))
    return tokens


class _Parser:
    def __init__(self, tokens):
        self.tokens = tokens
        self.i = 0

    def peek(self):
        return self.tokens[self.i] if self.i < len(self.tokens) else (None, None)

    def next(self):
        tok = self.peek()
        self.i += 1
        return tok

    def parse_document(self):
        doc = {}
        section = None
        while self.i < len(self.tokens):
            kind, val = self.peek()
            if kind == "punct" and val == "[":
                self.next()
                k2, name = self.next()
                if k2 == "ident" or k2 == "str":
                    section = doc.setdefault(_unquote(name), {})
                self._skip_to("]", "=")
                continue
            if kind == "ident" or kind == "str":
                key = _unquote(val)
                self.next()
                if self.peek()[1] in (":", "="):
                    self.next()
                    value = self.parse_value()
                    if section is not None:
                        section[key] = value
                    else:
                        doc.setdefault("__root__", {})[key] = value
                continue
            self.next()
        return doc

    def _skip_to(self, *stops):
        while self.i < len(self.tokens):
            if self.peek()[1] in stops:
                if self.peek()[1] == "]":
                    self.next()
                return
            self.next()

    def parse_value(self):
        kind, val = self.next()
        if kind == "punct":
            if val == "{":
                return self.parse_object()
            if val == "[":
                return self.parse_array()
            raise CfgError("unexpected %r" % val)
        if kind == "str":
            return _unquote(val)
        if kind == "num":
            return _number(val)
        if kind == "ident":
            low = val.lower()
            if low in ("true", "false"):
                return low == "true"
            if low in ("null", "nil"):
                return None
            if self.peek()[1] == "(":
                self.next()
                args = []
                while self.i < len(self.tokens) and self.peek()[1] != ")":
                    if self.peek()[1] == ",":
                        self.next()
                        continue
                    args.append(self.parse_value())
                if self.peek()[1] == ")":
                    self.next()
                return {"__call": val, "__args": args}
            return val
        return None

    def parse_object(self):
        obj = {}
        while self.i < len(self.tokens):
            kind, val = self.peek()
            if kind == "punct" and val == "}":
                self.next()
                return obj
            if kind == "punct" and val == ",":
                self.next()
                continue
            key_kind, key_val = self.next()
            if key_kind is None:
                break
            if key_kind == "punct":
                continue
            if self.peek()[1] in (":", "="):
                self.next()
                obj[_unquote(key_val)] = self.parse_value()
            # a bare value without a key is skipped
        raise CfgError("unterminated object")

    def parse_array(self):
        arr = []
        while self.i < len(self.tokens):
            kind, val = self.peek()
            if kind == "punct" and val == "]":
                self.next()
                return arr
            if kind == "punct" and val == ",":
                self.next()
                continue
            arr.append(self.parse_value())
        raise CfgError("unterminated array")


def _unquote(token: str) -> str:
    if len(token) >= 2 and token[0] == token[-1] and token[0] in "\"'":
        body = token[1:-1]
        return (
            body.replace('\\"', '"').replace("\\'", "'")
            .replace("\\n", "\n").replace("\\t", "\t").replace("\\\\", "\\")
        )
    return token


def _number(token: str):
    value = float(token)
    return int(value) if value.is_integer() and "." not in token and "e" not in token.lower() else value


def parse_cfg_text(text: str) -> dict:
    tokens = _tokenize(_strip_comments(text))
    return _Parser(tokens).parse_document()


def parse_cfg(path: Path) -> dict:
    return parse_cfg_text(Path(path).read_text(encoding="utf-8", errors="replace"))


def cfg_data(path: Path) -> dict:
    """Return the `data` payload of a game config file."""
    doc = parse_cfg(path)
    return _data_of(doc)


def _data_of(doc: dict) -> dict:
    if "main" in doc and isinstance(doc["main"], dict):
        if "data" in doc["main"]:
            payload = doc["main"]["data"]
            return payload if isinstance(payload, dict) else {}
    if "data" in doc and isinstance(doc["data"], dict):
        return doc["data"]
    return doc.get("__root__", {})


def as_float(value, default=0.0) -> float:
    try:
        return float(value)
    except (TypeError, ValueError):
        return default


def as_int(value, default=0) -> int:
    try:
        return int(value)
    except (TypeError, ValueError):
        return default


# --------------------------------------------------------------------------
# game installation model
# --------------------------------------------------------------------------

@dataclass
class Note:
    t: float
    lane: int
    kind: int = 0
    hold_end: float = 0.0
    voice: str = ""


@dataclass
class Chart:
    name: str
    icon: str = ""
    rating: float = 0.0
    speed: float = 0.0
    notes: list[Note] = field(default_factory=list)

    @property
    def duration(self) -> float:
        end = 0.0
        for n in self.notes:
            end = max(end, n.t, n.hold_end)
        return end


@dataclass
class Level:
    ident: str
    pack: str
    directory: Path
    title: str = ""
    character: str = ""
    song: str = ""
    song_offset: float = 0.0
    note_offset: float = 0.0
    charts: list[Chart] = field(default_factory=list)
    colors: list[list[int]] = field(default_factory=list)

    @property
    def rel_dir(self) -> str:
        return (Path("data") / self.pack / self.directory.name).as_posix()

    @property
    def song_rel(self) -> str:
        if not self.song:
            return ""
        return (Path("data") / self.pack / self.directory.name / "audio" / self.song).as_posix()

    def to_manifest(self) -> dict:
        return {
            "id": self.ident,
            "dir": self.rel_dir,
            "title": self.title,
            "character": self.character,
            "song": self.song_rel,
            "song_offset": self.song_offset,
            "note_offset": self.note_offset,
            "colors": self.colors,
            "charts": [
                {
                    "name": c.name,
                    "icon": c.icon,
                    "rating": c.rating,
                    "speed": c.speed,
                    "notes": len(c.notes),
                    "duration": round(c.duration, 3),
                }
                for c in self.charts
            ],
        }


def _lane_colors(raw) -> list[list[int]]:
    colors = []
    if isinstance(raw, dict):
        for lane in range(8):
            entry = raw.get(str(lane), raw.get(lane))
            if isinstance(entry, list) and len(entry) >= 3:
                colors.append([as_int(v) for v in entry[:4]])
    return colors


def _chart_from_node(node: dict) -> Chart:
    chart = Chart(
        name=str(node.get("name") or "Chart"),
        icon=str(node.get("icon") or ""),
        rating=as_float(node.get("rating")),
        speed=as_float(node.get("speed")),
    )
    for raw in node.get("notes") or []:
        if not isinstance(raw, dict):
            continue
        chart.notes.append(
            Note(
                t=as_float(raw.get("timestamp")),
                lane=max(0, min(7, as_int(raw.get("input_type")))),
                kind=as_int(raw.get("note_modifier")),
                hold_end=as_float(raw.get("hold_end_timestamp")),
                voice=str(raw.get("trigger_voice") or ""),
            )
        )
    chart.notes.sort(key=lambda n: n.t)
    return chart


def _legacy_charts(notes_doc: dict, bpm: float) -> list[Chart]:
    """The old `chart: [[beat, lane, kind], ...]` format used by base_level."""
    payload = notes_doc if "chart" in notes_doc else _data_of(notes_doc)
    rows = payload.get("chart") if isinstance(payload, dict) else None
    if not isinstance(rows, list):
        return []
    beat = 60.0 / (bpm if bpm > 1.0 else 128.0)
    chart = Chart(name="Chart")
    for row in rows:
        if isinstance(row, dict):
            # bb_vol_2 style: objects with the same fields as modern notes,
            # but timestamps measured in beats.
            chart.notes.append(
                Note(
                    t=as_float(row.get("timestamp")) * beat,
                    lane=max(0, min(7, as_int(row.get("input_type")))),
                    kind=as_int(row.get("note_modifier")),
                    hold_end=as_float(row.get("hold_end_timestamp")) * beat,
                )
            )
        elif isinstance(row, list) and len(row) >= 2:
            chart.notes.append(
                Note(t=as_float(row[0]) * beat, lane=as_int(row[1]), kind=as_int(row[2]) if len(row) > 2 else 0)
            )
    chart.notes.sort(key=lambda n: n.t)
    return [chart] if chart.notes else []


def load_level(directory: Path, pack: str) -> Level | None:
    config = directory / "config"
    meta_path = config / "meta.cfg"
    notes_path = config / "notes.cfg"
    if not meta_path.is_file() or not notes_path.is_file():
        return None

    meta = cfg_data(meta_path)
    settings = cfg_data(config / "settings.cfg") if (config / "settings.cfg").is_file() else {}
    asset = cfg_data(config / "asset.cfg") if (config / "asset.cfg").is_file() else {}

    level = Level(
        ident=directory.name,
        pack=pack,
        directory=directory,
        title=str(meta.get("level_name") or directory.name),
        character=str(meta.get("character") or ""),
        song=str(asset.get("song_path") or meta.get("song_path") or ""),
        song_offset=as_float(settings.get("song_offset")),
        note_offset=as_float(settings.get("note_offset")),
    )

    notes_doc = parse_cfg(notes_path)
    payload = _data_of(notes_doc)
    bpm = as_float(settings.get("bpm"), 128.0)
    if isinstance(payload.get("charts"), list):
        level.charts = [_chart_from_node(node) for node in payload["charts"] if isinstance(node, dict)]
    else:
        level.charts = _legacy_charts(notes_doc, bpm)
    level.colors = _lane_colors(payload.get("colors"))
    return level


@dataclass
class Install:
    root: Path
    data: Path
    exe: Path | None
    engine: str = ""

    def levels(self) -> list[Level]:
        found = []
        for pack_dir in sorted(p for p in self.data.iterdir() if p.is_dir()):
            for level_dir in sorted(p for p in pack_dir.iterdir() if p.is_dir()):
                level = load_level(level_dir, pack_dir.name)
                if level is not None:
                    found.append(level)
        return found


def read_engine_version(exe: Path) -> str:
    try:
        with exe.open("rb") as handle:
            carry = b""
            for _ in range(512):  # up to 512 MiB scanned
                chunk = handle.read(1 << 20)
                if not chunk:
                    break
                match = ENGINE_MARKER.search(carry + chunk)
                if match:
                    return match.group().decode("ascii", "replace")
                carry = chunk[-64:]
    except OSError:
        pass
    return ""


def find_install(hint: str | None) -> Install:
    candidates = []
    if hint:
        candidates.append(Path(hint))
    candidates.append(Path.cwd())
    if (Path.cwd() / "Beat Banger [Build 26528234]").exists():
        candidates.append(Path.cwd() / "Beat Banger [Build 26528234]")

    for base in candidates:
        if not base.exists():
            continue
        roots = [base] + [p for p in base.iterdir() if p.is_dir()] if base.is_dir() else [base]
        for root in roots:
            data = root / "data"
            if data.is_dir() and (root / "beatbanger.exe").is_file():
                return Install(
                    root=root,
                    data=data,
                    exe=root / "beatbanger.exe",
                    engine=read_engine_version(root / "beatbanger.exe"),
                )
    raise SystemExit(
        "error: no Beat Banger installation found.\n"
        "Pass --game with the folder that contains beatbanger.exe and data/."
    )


# --------------------------------------------------------------------------
# staging
# --------------------------------------------------------------------------

def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for block in iter(lambda: handle.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def copy_with_record(src: Path, dst: Path, files: list[dict], base: Path | None = None) -> int:
    dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(src, dst)
    size = dst.stat().st_size
    record = dst.relative_to(base) if base is not None else dst
    files.append({"path": record.as_posix(), "size": size, "sha256": sha256_file(dst)})
    return size


def level_file_set(level: Level, with_sfx: bool, with_cutscene: bool) -> list[Path]:
    files: list[Path] = []
    config = level.directory / "config"
    if config.is_dir():
        files.extend(sorted(config.glob("*.cfg")))
    images = level.directory / "images"
    if images.is_dir():
        files.extend(sorted(images.glob("*.png")))
    if level.song:
        song = level.directory / "audio" / level.song
        if song.is_file():
            files.append(song)
    if with_sfx:
        audio = level.directory / "audio"
        if audio.is_dir():
            files.extend(sorted(p for p in audio.glob("*.ogg") if p.name != level.song))
    if with_cutscene:
        cutscene = level.directory / "cutscene"
        if cutscene.is_dir():
            files.extend(sorted(p for p in cutscene.rglob("*") if p.is_file()))
    return files


def cmd_detect(args) -> int:
    install = find_install(args.game)
    levels = install.levels()
    payload = {
        "root": str(install.root),
        "engine": install.engine,
        "levels": [level.to_manifest() for level in levels],
        "total_notes": sum(len(c.notes) for level in levels for c in level.charts),
    }
    if args.json:
        print(json.dumps(payload, indent=2))
        return 0

    print("Beat Banger installation : %s" % install.root)
    print("Engine                   : %s" % (install.engine or "unknown"))
    print("Levels                   : %d" % len(levels))
    print()
    print("%-12s %-26s %-12s %5s %7s %8s %8s" % ("id", "title", "song", "diff", "notes", "length", "offset"))
    print("-" * 84)
    for level in levels:
        diffs = len(level.charts)
        notes = sum(len(c.notes) for c in level.charts)
        length = max((c.duration for c in level.charts), default=0.0)
        print(
            "%-12s %-26s %-12s %5d %7d %7.0fs %8.2f"
            % (level.ident, level.title[:26], level.song[:12] or "-", diffs, notes, length, level.note_offset)
        )
    return 0


def cmd_parity(args) -> int:
    """Compile the Rust cfg parser to WebAssembly and compare it with the
    reference loader over every level in the install."""
    rustc = shutil.which("rustc")
    runner = shutil.which("bun")
    if runner is None:
        raise SystemExit("error: bun not found (needed to run the WebAssembly parity harness)")
    if rustc is None:
        raise SystemExit("error: rustc not found (install nightly: rustup toolchain install nightly)")

    install = find_install(args.game)
    levels = install.levels()

    out_dir = REPO_ROOT / "out" / "parity"
    out_dir.mkdir(parents=True, exist_ok=True)
    wasm = out_dir / "bb_engine_rs.wasm"
    source = REPO_ROOT / "rust" / "engine" / "src" / "lib.rs"
    if not source.is_file():
        raise SystemExit("error: %s missing" % source)

    command = [
        rustc,
        "--edition",
        "2021",
        "--target",
        "wasm32-unknown-unknown",
        "--crate-type",
        "cdylib",
        "-C",
        "panic=abort",
        "-O",
        str(source),
        "-o",
        str(wasm),
    ]
    print("rustc   : wasm32-unknown-unknown cdylib")
    completed = subprocess.run(command)
    if completed.returncode != 0:
        return completed.returncode

    expected = {}
    for level in levels:
        key = (Path(level.pack) / level.directory.name).as_posix()
        expected[key] = [len(level.charts), sum(len(c.notes) for c in level.charts)]
    expected_path = out_dir / "expected.json"
    expected_path.write_text(json.dumps(expected, indent=2), encoding="utf-8")

    print("harness : %d levels" % len(expected))
    env = {
        **os.environ,
        "WASM": str(wasm),
        "DATA": str(install.root / "data"),
        "EXPECTED": str(expected_path),
    }
    return subprocess.run([runner, str(REPO_ROOT / "tools" / "parity.mjs")], env=env).returncode


def cmd_charts(args) -> int:
    install = find_install(args.game)
    levels = install.levels()
    if args.level:
        wanted = set(args.level)
        levels = [level for level in levels if level.ident in wanted]
        if not levels:
            raise SystemExit("error: no level matched %s" % ", ".join(args.level))
    out = []
    for level in levels:
        entry = level.to_manifest()
        entry["chart_data"] = [
            {
                "name": chart.name,
                "rating": chart.rating,
                "speed": chart.speed,
                "first_note": chart.notes[0].t if chart.notes else None,
                "last_note": chart.notes[-1].t if chart.notes else None,
                "lanes": sorted({n.lane for n in chart.notes}),
                "kinds": sorted({n.kind for n in chart.notes}),
                "holds": sum(1 for n in chart.notes if n.hold_end > 0),
            }
            for chart in level.charts
        ]
        out.append(entry)
    print(json.dumps(out, indent=2))
    return 0


def cmd_stage(args) -> int:
    install = find_install(args.game)
    levels = install.levels()
    if args.levels and args.levels != ["all"]:
        wanted = set(args.levels)
        levels = [level for level in levels if level.ident in wanted]
        if not levels:
            raise SystemExit("error: no level matched %s" % ", ".join(args.levels))

    root = Path(args.out).resolve() / SD_PREFIX
    if args.clean and root.exists():
        shutil.rmtree(root)
    root.mkdir(parents=True, exist_ok=True)

    files: list[dict] = []
    total = 0
    for level in levels:
        sources = level_file_set(level, args.with_sfx, args.with_cutscene)
        for src in sources:
            rel = src.relative_to(install.data)
            total += copy_with_record(src, root / "data" / rel, files, root)

    if args.with_sfx:
        common = install.data / "_common"
        for src in sorted(p for p in common.rglob("*.ogg") if p.is_file()):
            total += copy_with_record(src, root / "data" / src.relative_to(install.data), files, root)

    manifest = {
        "format": FORMAT_VERSION,
        "tool": "bbforge %s" % TOOL_VERSION,
        "generated": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
        "engine": install.engine,
        "levels": [level.to_manifest() for level in levels],
        "files": files,
        "total_bytes": total,
    }
    manifest_path = root / MANIFEST_NAME
    manifest_path.write_text(json.dumps(manifest, indent=1), encoding="utf-8")

    print("staged  : %s" % root)
    print("levels  : %d" % len(levels))
    print("files   : %d" % len(files))
    print("size    : %.1f MiB" % (total / (1 << 20)))
    print()
    print("Copy the '%s' folder to your SD card root, then run beatbanger-nx.nro." % SD_PREFIX.as_posix())
    return 0


def cmd_verify(args) -> int:
    root = Path(args.root).resolve()
    manifest_path = root / SD_PREFIX / MANIFEST_NAME
    if not manifest_path.is_file():
        manifest_path = root / MANIFEST_NAME
    if not manifest_path.is_file():
        raise SystemExit("error: %s not found. Run `stage` first." % MANIFEST_NAME)

    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    base = manifest_path.parent
    missing, corrupt = [], []
    for entry in manifest.get("files", []):
        target = base / entry["path"]
        if not target.is_file():
            missing.append(entry["path"])
            continue
        if target.stat().st_size != entry["size"]:
            corrupt.append("%s (size %d != %d)" % (entry["path"], target.stat().st_size, entry["size"]))
            continue
        if not args.fast and sha256_file(target) != entry["sha256"]:
            corrupt.append("%s (sha256 mismatch)" % entry["path"])

    print("manifest: %s" % manifest_path)
    print("files   : %d" % len(manifest.get("files", [])))
    print("levels  : %d" % len(manifest.get("levels", [])))
    if missing:
        print("\nmissing (%d):" % len(missing))
        for path in missing[:20]:
            print("  %s" % path)
    if corrupt:
        print("\ncorrupt (%d):" % len(corrupt))
        for path in corrupt[:20]:
            print("  %s" % path)
    ok = not missing and not corrupt
    print("\n%s" % ("OK - staged data matches the manifest" if ok else "FAILED - re-run stage"))
    return 0 if ok else 1


# --------------------------------------------------------------------------
# build
# --------------------------------------------------------------------------

def find_devkitpro() -> Path | None:
    env = os.environ.get("DEVKITPRO")
    if env and Path(env).is_dir():
        return Path(env)
    for candidate in (Path("/opt/devkitpro"), Path("C:/devkitPro"), Path("/usr/local/devkitpro")):
        if candidate.is_dir():
            return candidate
    return None


def msys_path(path: Path) -> str:
    drive = path.drive.rstrip(":").lower()
    rest = path.as_posix().split(":", 1)[-1]
    return "/%s%s" % (drive, rest)


def run_build(args) -> int:
    devkitpro = find_devkitpro()
    if devkitpro is None:
        raise SystemExit("error: devkitPro not found. Set DEVKITPRO or install it at /opt/devkitpro.")
    nro_dir = REPO_ROOT / "nro"
    if not (nro_dir / "Makefile").is_file():
        raise SystemExit("error: %s/Makefile missing" % nro_dir)

    jobs = str(args.jobs or max(1, (os.cpu_count() or 2)))

    if os.name == "nt":
        bash = devkitpro / "msys2" / "usr" / "bin" / "bash.exe"
        if not bash.is_file():
            raise SystemExit("error: %s missing (needed to drive make on Windows)" % bash)
        recipe = "make -C '%s' %s-j%s" % (msys_path(nro_dir), "clean " if args.clean else "", jobs)
        command = [str(bash), "-lc", recipe]
        env = {"MSYSTEM": "MINGW64"}
    else:
        command = ["make", "-C", str(nro_dir)]
        if args.clean:
            command.append("clean")
        command.append("-j" + jobs)
        env = {}

    print("build   : %s" % " ".join(command))
    completed = subprocess.run(command, cwd=str(REPO_ROOT), env={**os.environ, **env})
    if completed.returncode != 0:
        return completed.returncode

    produced = sorted(nro_dir.glob("*.nro"), key=lambda p: p.stat().st_mtime, reverse=True)
    if not produced:
        raise SystemExit("error: make finished but no .nro was produced")
    dist = REPO_ROOT / "dist"
    dist.mkdir(exist_ok=True)
    target = dist / produced[0].name
    shutil.copy2(produced[0], target)
    print("\nartifact: %s (%.1f MiB)" % (target, target.stat().st_size / (1 << 20)))
    return 0


def cmd_doctor(args) -> int:
    ok = True
    print("bbforge %s" % TOOL_VERSION)
    print("python   : %s (%s)" % (sys.version.split()[0], sys.platform))

    devkitpro = find_devkitpro()
    if devkitpro:
        print("devkitPro: %s" % devkitpro)
    else:
        ok = False
        print("devkitPro: MISSING (set DEVKITPRO)")

    for label, path in (
        ("make     ", devkitpro / "msys2/usr/bin/make.exe" if devkitpro and os.name == "nt" else Path("/usr/bin/make")),
        ("elf2nro  ", devkitpro / "tools/bin/elf2nro.exe" if devkitpro else Path("elf2nro")),
        ("SDL2     ", devkitpro / "portlibs/switch/lib/libSDL2.a" if devkitpro else Path("libSDL2.a")),
        ("libnx    ", devkitpro / "libnx/switch_rules" if devkitpro else Path("switch_rules")),
    ):
        if path.is_file():
            print("%s: ok (%s)" % (label, path))
        elif os.name == "nt" or label.strip() in ("make", "elf2nro"):
            print("%s: MISSING (%s)" % (label, path))
            ok = False

    try:
        install = find_install(args.game)
        print("game     : %s" % install.root)
        print("engine   : %s" % (install.engine or "unknown"))
        print("levels   : %d" % len(install.levels()))
    except SystemExit:
        print("game     : not found (pass --game)")
        ok = False

    print("\n%s" % ("ready" if ok else "some checks failed"))
    return 0 if ok else 1


# --------------------------------------------------------------------------
# CLI
# --------------------------------------------------------------------------

def main(argv=None) -> int:
    parser = argparse.ArgumentParser(prog="bbforge", description=__doc__.splitlines()[0])
    parser.add_argument("--game", help="Beat Banger folder (contains beatbanger.exe and data/)")
    sub = parser.add_subparsers(dest="command", required=True)

    detect = sub.add_parser("detect", help="find the installation and list levels")
    detect.add_argument("--json", action="store_true")
    detect.set_defaults(func=cmd_detect)

    parity = sub.add_parser("parity", help="compare the Rust cfg parser with the reference loader")
    parity.set_defaults(func=cmd_parity)

    charts = sub.add_parser("charts", help="dump parsed charts as JSON")
    charts.add_argument("--level", action="append", help="level id (repeatable)")
    charts.set_defaults(func=cmd_charts)

    stage = sub.add_parser("stage", help="copy game data to an SD card staging folder")
    stage.add_argument("--out", required=True, help="staging root (becomes <out>/switch/beatbanger)")
    stage.add_argument("--levels", nargs="+", default=["all"], help="level ids, or all")
    stage.add_argument("--with-sfx", action="store_true", help="also copy sound effects")
    stage.add_argument("--with-cutscene", action="store_true", help="also copy cutscene images and video")
    stage.add_argument("--clean", action="store_true", help="delete the staging folder first")
    stage.set_defaults(func=cmd_stage)

    verify = sub.add_parser("verify", help="check staged data against its manifest")
    verify.add_argument("--root", required=True, help="staging root or <root>/switch/beatbanger")
    verify.add_argument("--fast", action="store_true", help="size check only, skip sha256")
    verify.set_defaults(func=cmd_verify)

    build = sub.add_parser("build", help="build the .nro with devkitA64")
    build.add_argument("-j", "--jobs", type=int, help="parallel compile jobs")
    build.add_argument("--clean", action="store_true")
    build.set_defaults(func=run_build)

    doctor = sub.add_parser("doctor", help="check the toolchain and the game install")
    doctor.set_defaults(func=cmd_doctor)

    args = parser.parse_args(argv)
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
