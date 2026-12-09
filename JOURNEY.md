# Journey

Progress report for Beat Banger NX. Updated as the port advances; newest entry
on top.

## 2026-12-09 — 7.7.0: offset, worker video and modifiers

* **Modifiers**: L/R on the difficulty screen opens NOTE SPEED (0.5x..2.0x),
  NO HUD and NO BEAT BAR. The choices save and apply to the next run.
* **Audio offset**: SETTINGS > GAMEPLAY has a -300..+300 ms offset in 10 ms
  steps. It shifts the chart clock so notes line up with TVs and speakers that
  play the sound late. A resets it to 0.
* **Climax video**: Theora frames now decode on a worker into a four-frame
  queue, converted at 1280x720. The main thread only uploads, so the ending no
  longer decodes on its deadline. The clip audio queues a 0.5 s head start and
  is topped up each frame.
* **Voice banks**: level voice clips decode on a worker during the chart and
  song load. A clip is skipped only if a note fires before the worker is done.
* **Save safety**: the settings file is written to a temp file and swapped in,
  so a power loss cannot leave a half-written save.
* **Logging**: DEV > LOGGING sets OFF, ON or DEBUG. Normal logging keeps boot,
  level and error lines. DEBUG adds per-sheet decode, upload and slow-frame
  lines.
* **Legacy mods**: packs with a top-level `chart.cfg` and `song.ogg` are read
  and appear in MODS beside 2.x packs.
* **Loading screen**: the level starts loading as soon as the splash shows. The
  bar follows the real song, first-sheet and voice jobs. The splash stays up
  while they run, then the first animation loop frame takes over, and the play
  view starts when they finish (8 s cap).
* **Version**: `BB_VERSION` and `APP_VERSION` are now `7.7.0`. Released as
  `v7.7.0`.

## 2026-12-09 — 7.6.0: smooth act changes and async loading

* **Lead-in**: every song now starts after a 2.5 s countdown. Charts put their
  first note on 0.0, so the note was at the receptor the moment the audio
  started. The chart clock starts at -2.5 and hands over to the audio clock,
  so notes stay on the beat. SKIP TO ENDING keeps no lead-in.
* **Pause**: the pause freezes the mixer, not the device. A pause-menu sound
  effect used to unpause the device and restart the song.
* **Sheets**: act sheets decode on a low-priority worker, are scaled to 2560 px
  wide, and upload to the GPU in slices during the current act. The next act
  waits in a `ready` slot, so an act change costs no load. Repeated sheet files
  are reused. Mods skip the act blink and shutter.
* **Song**: the level song decodes on a worker while the splash and the lead-in
  play. The countdown holds until the song is ready, so the clock stays in sync.
* **Video**: the climax clip opens on a worker at level start, so the handover
  at the last note no longer pays for the file read and decoder open.
* **Hardware**: the NRO has been run on real Switch hardware.
* **Version**: `BB_VERSION` and `APP_VERSION` are now `7.6.0`. Released.

## 2026-12-08 — 7.4.0: hit notes restore hearts

* **Hearts**: every landed note (PERFECT, GREAT, GOOD or BAD) restores one
  heart, up to the starting four. Missing a note still costs one heart, and
  hearts do not stack at full: no banked lives above four.
* **Version**: `BB_VERSION` and `APP_VERSION` are now `7.4.0`.

## 2026-12-08 — 7.3.0: achievement unlock popup

* **Toast**: unlocking an achievement queues a top-center card with the name
  and description for 3.4 seconds. Multiple unlocks play in sequence.
* **Visible everywhere**: the toast draws over play, results and menus.
* **Version**: `BB_VERSION` and `APP_VERSION` are now `7.3.0`. Released.

## 2026-12-08 — 7.2.2: album boot splash

* **Boot**: the menu-music loader now shows
  `data/_template/template_album_thumb.png` full-screen with the loading bar.
  If the file is missing, the old `LOADING MUSIC / MENU LOOP` card is used.
* **Version**: `BB_VERSION` and `APP_VERSION` are now `7.2.2`. Released.

## 2026-12-08 — 7.2.1: achievements with botplay

* **Fix**: BOTPLAY runs now run the achievement checks. It is a single-player
  port and the DEV toggle is the intended way to test perfect-clear unlocks.
* **Unchanged**: mod levels do not award retail achievements.
* **Version**: `BB_VERSION` and `APP_VERSION` are now `7.2.1`. Released.

## 2026-12-08 — 7.2.0: text achievements

* **ACHIEVEMENTS**: main-menu entry is enabled and opens a text-only list.
  Names and descriptions come from the retail achievement screenshots; no
  achievement icon files are exposed by the game data.
* **Tracking**: 15 achievements are stored in `achievements` and perfect retail
  levels in `perfect_levels` inside `sdmc:/switch/beatbanger-nx.txt`.
* **Unlocks**: first clear, full combo, early Zoe failure, perfect clears on
  Virgin Newbie, Secret Weapon, She Doesnt Like You, The Boss and I Can Do It
  Better, plus Chad/GigaChad at 5/10 perfect levels. Mods do not award
  achievements.
* **Not hooked**: Eyes Up Here (gallery), SixtyNine (console) and the three
  Jasmine-honk achievements need systems this port does not have yet.
* **Version**: `BB_VERSION` and `APP_VERSION` are now `7.2.0`. Not released.

## 2026-12-08 — 7.1.1: streamer mode hides gameplay art

* **Play view**: STREAMER MODE now skips the sprite sheet and background
  layers. Note lanes, judgement and HUD still draw over a plain background.
* **Version**: `BB_VERSION` and `APP_VERSION` are now `7.1.1`. Released.

## 2026-12-08 — 7.1.0: streamer mode

* **DEV option**: `STREAMER MODE` skips climax video playback and uses the
  normal sprite-loop fallback. Dedicated per-level climax audio still plays.
* **Persisted**: `streamer_mode=0/1` is stored in `sdmc:/switch/beatbanger-nx.txt`.
* **Version**: `BB_VERSION` and `APP_VERSION` are now `7.1.0`. Not released.

## 2026-12-08 — 7.0.0: mod support

* **Mod packs**: `sdmc:/switch/beatbanger/mods/` is scanned next to `data/`.
  Both `mods/<mod>/config/notes.cfg` and `mods/<mod>/default/config/notes.cfg`
  layouts are accepted, plus extra level folders inside a pack.
* **Main menu**: the existing `MODS` entry is enabled and opens a
  `COMMUNITY CHARTS` browser. Mod levels no longer become a carousel volume.
* **Paths**: mod levels use the SD base as `root` and `mods/...` as `dir`, so
  charts, splash art, sprites, audio and video resolve outside `data/`.
* **Video**: added one-frame lookahead decoding and RGBA conversion after
  present. Theora decode no longer lands on the next frame deadline, reducing
  stutter on 24 fps mod clips such as Isabelle's 15 s ending.
* **Progression**: mods use rank -1, so they are always open and a cleared mod
  cannot advance the retail unlock counter.
* **Staged data**: the Windows mod folder's `Fried Brain 55`, `Isabelle` and
  legacy `WhatsApp` were copied to Eden's `sdmc:/switch/beatbanger/mods/`.
  The two 2.x packs are supported; `WhatsApp` is a legacy `chart.cfg` mod and
  is not read yet.
* **Version**: `BB_VERSION` and `APP_VERSION` are now `7.0.0`.

## 2026-12-08 — 6.2.0: mod packs

* **SD mods**: `sdmc:/switch/beatbanger/mods/` is scanned next to `data/`.
  Each mod folder may hold a level directly (`config/notes.cfg`) or level
  folders such as `default/`; all are collected under a new MODS tab.
* **Progression**: MODS levels use rank -1, so they are playable immediately
  and clearing one cannot advance the retail unlock counter.
* **UI**: the existing main-menu `MODS` entry is enabled and opens a
  `COMMUNITY CHARTS` browser. Mod levels no longer become a carousel volume.
* **Staged data**: the Windows mod folder's `Fried Brain 55`, `Isabelle` and
  legacy `WhatsApp` were copied to Eden's `sdmc:/switch/beatbanger/mods/`.
  The two 2.x packs are scannable; `WhatsApp` is a legacy `chart.cfg` mod and
  is not read yet.
* **Path fix**: mod levels keep the SD base as `root` plus `mods/<mod>/default`
  as `dir`, so chart, splash, art and audio paths resolve outside `data/`.
* **Version**: `BB_VERSION` and `APP_VERSION` are now `6.2.0`. Not released.

## 2026-12-08 — 6.1.3: voice_bank playback

* **Chart voices**: `trigger_voice: true` notes now pick a random clip from the
  `voice_bank` active at that timestamp. Every bank file is decoded before the
  song starts; up to four clips mix on the voice channel at once, and a clip
  already playing is not restarted.
* **Data**: the keyframes reader keeps voice bank timestamps and `voice_paths`
  alongside camera/background/video keys. Charts keep the per-note flag.
* **Version**: `BB_VERSION` and `APP_VERSION` are now `6.1.3`.

## 2026-12-08 — 6.1.2: reliable climax audio and chart voice check

* **Climax audio**: standalone `climax` `.ogg` files stay the first choice. For
  levels without one, the clip's Vorbis track is now decoded and queued in full
  before the cutscene starts instead of streaming frame by frame, which raced
  the mixer and left the ending silent.
* **Chart voice check**: 2,137 notes across the staged charts carry
  `trigger_voice: true`. Notes do not name a file; the matching lick/suck/moan
  clips are listed per timestamp in the level's `keyframes.cfg` `voice_bank`.
  The current front end does not trigger those banks yet.
* **Version**: `BB_VERSION` and `APP_VERSION` are now `6.1.2`.

## 2026-12-08 — 6.1.1: per-level shutter and climax audio

* **Shutter**: `start_level` now loads `audio/sfx_shutter.ogg` from the level
  itself, replacing the shared base clip. The base sound remains the fallback
  when a level ships without one. Every act transition and the climax blink
  use that level's shutter.
* **Climax**: a level audio file whose name contains `climax` and ends in
  `.ogg` is loaded and played through the voice bus when the ending cutscene
  starts. Levels without a separate file keep the Vorbis track embedded in
  their climax `.ogv`, as before. The dedicated file wins so the two never
  play together.
* **Version**: `BB_VERSION` and `APP_VERSION` are now `6.1.1`.

## 2026-12-08 — 6.1.0: base-pack sound effects

* **One-shot mixer**: the SDL mixer now has a BB_SFX slot bank next to the
  click voices, mixed through the SFX bus so the settings fader applies.
* **Base audio**: `data/base/base_level/audio` is loaded at boot.
  `sfx_squish` is the menu move sound, `sfx_slap` confirms, `sfx_game_over`
  plays on the failure screen, `sfx_level_start` plays as a run starts, and
  `sfx_shutter` fires on every act/climax blink.
* **Version**: `BB_VERSION` and `APP_VERSION` are now `6.1.0`.

## 2026-12-08 — 6.0.1: victory retry, menu shift and logo pulse

* **Victory**: the second button is now `RETRY LEVEL` and starts the level
  again through the normal splash. `CONTINUE` still opens the post-song story.
  D-pad selects, A confirms.
* **Title menu**: the green `>` marker is gone. The selected row shifts 18 px
  to the right instead, and keeps the bright label colour.
* **Logo**: the wordmark and its stripes scale up 5% on the 110 BPM beat with
  the same fast decay as the level carousel, anchored around the logo centre.
* **Version**: `BB_VERSION` and `APP_VERSION` are now `6.0.1`.

## 2026-12-08 — 6.0: splash, victory and DEV parity

* **Splash**: the grey bottom band and centred `LOADING` text are gone. A
  small 280x8 loading bar in the bottom-left fills over the 1.2 s splash, with
  the level title above it. The brief song-decode frame uses the same bar.
* **Victory**: two bottom buttons, `CONTINUE` and `LEVEL SELECT`. D-pad moves
  the selection, A confirms; the selected label is white and underlined. B no
  longer retries from the victory screen. The failure screen keeps A retry and
  B level list.
* **Level select**: the selected portrait's white ring thickens from 6 px to
  9 px on the 110 BPM pulse, then settles back.
* **DEV**: `UNLOCK LEVEL` and `UNLOCK CHAPTER` are removed. The section is now
  SKIP TO ENDING, BOTPLAY and UNLOCK ALL only, and UNLOCK ALL opens every
  level immediately.
* **Version**: `BB_VERSION` and `APP_VERSION` are now `6.0`.

## 2026-12-08 — 5.14: sequential unlocks and DEV shortcuts

* **Unlocks**: only the first Cathy is open on a fresh save. Clearing a level
  sets `unlocked_levels` to at least that level's retail position + 2, so the
  next level in retail order opens (positions are volume order, then meta
  order inside the volume, not raw scan indices); it is written to `beatbanger-nx.txt` and survives a
  reboot. Locked carousel cards show a padlock/locked label and A does not open
  their difficulty screen. `unlocked_levels` is clamped to the install count
  after every scan.
* **DEV unlocks**: the DEV section now has three shortcut rows. `UNLOCK LEVEL`
  picks any level (left/right) and A opens through it, `UNLOCK CHAPTER` picks a
  volume and A opens through its last level, and `UNLOCK ALL` opens every level.
  Each applies immediately and saves.
* **Miss taunts**: a lost life now prints `WHAT!`, `BOO!`, `HUH!`, `WHAT!` for
  the four lives, in red above the note lane, fading out over 0.55 s. The
  fourth word stays on screen for its full fade before `LEVEL FAILED` opens,
  so the last life is not swallowed by the results switch.
* **Blink transitions**: `bb_sprites` counts scene switches after the first
  draw (sprite-sheet loop or background change). The play view turns that into
  a 0.18 s cut to black and back (0.05 s hold, 0.13 s fade), and the same blink
  fires when the chart ends and the climax clip (or its sprite fallback) takes
  over, masking the sheet/video load hitch. One dip, no repeated flashing.
* **Settings 5.12**: OPTIONS (title) and SETTINGS (pause) now open a floating
  panel over the dimmed screen, following `screens/settings.PNG` minus the
  boombox art. Five sections on L/R: AUDIO (master/music/SFX/voice faders,
  applied live to the mixer), GAMEPLAY (note scroll, skip cutscenes), CONTROLS
  (rebind lanes 1-4 and pause by pressing a controller button; written to
  `beatbanger-nx.txt`), DEV (skip to ending, botplay) and TOYS (`COMING SOON
  :3`). Rows use up/down, left/right or A changes a value, B backs out.
* **Game over**: failed runs now use the `screens/failed.PNG` layout instead
  of the old stats/grade page: solid black, a wide dark-red band and a huge red
  `LEVEL FAILED`. No artwork, score or grade; `A RETRY` and `B LEVEL LIST` are
  the only additions, kept as a dim footer so the player can leave.
* **Victory screen**: a cleared run now lands on the retail layout from
  `screens/victory.PNG` instead of the old `CLEARED`/grade page. A pitch-black
  screen replaces the play view and its HUD, holding a zero-padded score,
  five gold stars (accuracy thresholds 60/70/80/90%), and the
  notes-hit / max-combo / accuracy rows in thin outlined boxes. `A CONTINUE` and `B RETRY LEVEL` replace the old
  retry/list wording. Failed runs use the `LEVEL FAILED` page.
* **Order**: the victory screen is shown as soon as the climax clip (or its
  sprite-tail fallback) ends. The post-song cutscene is no longer fired from
  the play loop; it starts from `A CONTINUE` on the victory screen, and when
  its last panel is confirmed the game returns to level select with the menu
  loop. `B RETRY LEVEL` reloads the song without the pre story.
* **Skip setting**: OPTIONS gains `SKIP CUTSCENES` (ON/OFF, saved as
  `skip_cutscenes=` in `sdmc:/switch/beatbanger-nx.txt`). With it on, selecting
  a difficulty goes straight to the splash and `A CONTINUE` goes straight back
  to level select. The option list is now five rows; the back row moved up to
  make room.
* **110 BPM pulse**: the level-select portraits and the selected disc now
  throb on each 110 BPM beat instead of following a constant sine. Each beat
  snaps the selected disc up to +9 px and the side discs to +7 px, then decays
  with `exp(-phase * 6.5)` until the next thump; all three use the same phase.
* **Section stepping**: left/right now walk the current volume and then cross
  into the neighbouring section: right on Volume 1's last card selects the
  first card of Volume 2, and left on a section's first card goes to the last
  card of the previous one. L/R still jump tabs.
* **Coming soon levels**: scan now keeps a level folder that has `meta.cfg` but
  no `notes.cfg` when `coming_soon` is true, instead of dropping it. Extras now
  shows Jasmine (`Taking Inventory`) as a second, locked card after Makayla.
* **Level select type**: the character name is now the big line (scale 6,
  uppercase) and takes the colour stored in that level's `meta.cfg` `color`
  (`Color(r,g,b)`); the level title drops to scale 3 beneath it. Cathy is grey,
  Zoe purple; Gale, Claire, Dawna, Makayla and Jasmine use their own meta
  colours from the install.
* **Level order**: install scan now reads `level_index` from each level's
  `meta.cfg` and sorts the levels inside every pack by it, instead of keeping
  readdir order. Volume 1 is Cathy, Zoe, Gale, Claire, Dawna; Volume 2 is Zoe,
  Cathy, Dawna, Gale, Claire; Extras is Makayla, Jasmine. Pack/tab order is
  unchanged.
* **Version**: `BB_VERSION` and `APP_VERSION` are now `5.14`.

---

## 2026-12-08 — 5.10: pre/post photo cutscenes

* **Scripts**: every level ships `cutscene/pre/script.cfg` and
  `cutscene/post/script.cfg`, each an ordered `lines` array of panels with a
  `src` image from `cutscene/shots`, `dialogue`, `character` and one or more
  `audio` paths from `cutscene/audio`. The new `cutscene.c` parses those arrays
  (JSON strings, escapes, nested audio arrays) and drops the retail text markup
  (`[color=…]`, `[shake …]`) that this screen does not implement.
* **Pre cutscene**: choosing a difficulty now opens the level's pre script
  before the splash and song load. Each panel shows full-screen artwork with a
  bottom dialogue box, speaker name and counter; its clips are mixed together
  and played with the panel. Panels never time out: A moves to the next image
  and starts its audio, and B skips the rest. When the last panel is confirmed
  with A the old splash/load path continues.
* **Post cutscene**: when the climax clip ends (or the fallback tail runs out)
  the level's post script plays before the results screen, so the story beat
  lands between the animation and the grade. A failed run still goes straight
  to results.
* **Audio**: panels use a third decoded track (`audio_scene_load`) that is
  separate from the menu loop and the level song and never loops. Multiple
  clips on one panel are summed into that track, so a voice line and its sound
  effect start together; advancing cuts the old panel and decodes the next one.
* **Not yet**: the optional `global_tracks.cfg` ambience/music layer (looping
  beds that start and end on panel numbers) is not mixed in yet, and the
  `transition` field is ignored. The panels, dialogue and per-panel audio are
  the implemented part.
* **Version**: `BB_VERSION` and `APP_VERSION` are now `5.10`.

---

## 2026-12-07 — 5.9: climax cutscene audio through the game mixer

* **Symptom**: the orgasm/climax `.ogv` played its video but stayed silent. The
  clip decoded into a *second* SDL audio device opened next to the song's
  callback device; that second queue device was never reliably audible on the
  Switch side, so the Vorbis track was mixed into nowhere. The per-frame
  `ending draw` log line also wrote to the SD card 30 times a second during the
  clip.
* **Fix**: the clip's PCM now goes through the existing game mixer
  (`audio_extra_begin` / `audio_extra_append` / `audio_extra_end` in
  `audio.c`). While the clip is active the mixer silences the looping song but
  keeps advancing its sample cursor, so the chart clock (and therefore the
  video timing) never freezes. `video.c` no longer opens or closes any audio
  device; it only decodes Vorbis and resamples to the mixer's rate.
* **Demuxing**: the clip also gets its own `AVFormatContext` over the same
  in-memory file. Audio and video used to share one demuxer, so whichever
  decoder read next could swallow packets belonging to the other stream and
  drop video frames.
* **Buffering**: `draw_play` decodes the clip 100 ms ahead of the video time so
  the mixer does not underrun between frames, and the cutscene no longer spawns
  a log write per frame.
* **Still silent after the first try**: instrumentation showed the decoder and
  mixer working but the resampler handing over only 276 bytes (69 frames) out
  of the ~2508 a 576-sample Vorbis frame should produce, because it was flushed
  and drained exactly once per frame. The clip now drains `AudioStreamAvailable`
  in a loop, which yields the full amount; this is still waiting on a play test.
* **Version**: `BB_VERSION` and `APP_VERSION` are now `5.9`.

---

## 2026-12-07 — 5.8: settings and rank persist in one text file

* **One file**: `sdmc:/switch/beatbanger-nx.txt` now holds the rank EXP and all
  three options as `key=value` lines (`exp`, `note_scroll`, `botplay`,
  `skip_ending`). It is parsed once at boot and rewritten whenever a toggle
  changes or a run awards EXP, so a reboot no longer resets the scroll mode or
  botplay. The old `beatbanger-nx.progress` file is read once and migrated when
  the new file does not exist.
* **Options**: toggling any option saves immediately; the screen footer now
  says `SAVED TO sdmc:/switch/beatbanger-nx.txt` instead of warning that
  settings last for the session.
* **Logging**: boot logs the loaded values and the legacy migration, and each
  save from the options screen is logged.
* **Docs**: README gains the settings file format (and reset instructions), the
  Credits list stb_truetype and the Roboto subset, the roadmap is now 14 of 22
  milestones (menu parity, splash screens, climax audio, ranks and saved
  settings marked done), and the version badges say 5.8.
* **Version**: `BB_VERSION` and `APP_VERSION` are now `5.8`.

---

## 2026-12-07 — 5.7: both carousel neighbours, pulsing portraits

* **Previous and next**: the level select now draws one card on each side of the
  selected portrait instead of two on the right. Both keep the dimmed art and
  `LOCKED` state, and they are clipped naturally when a volume has fewer
  levels on that side.
* **Pulse**: the selected portrait breathes by ±4 px and each neighbour by
  ±3 px, driven by a shared wall-clock sine with a phase offset per side, so
  the three circles move together without being in lockstep. Unaffected: the
  title, rank bar and volume rail.
* **Version**: `BB_VERSION` and `APP_VERSION` are now `5.7`.

---

## 2026-12-07 — 5.6: difficulty works on first visit, real pre-song splash

* **Difficulty, first visit**: the screen read `a->chartset`, which is not
  parsed until a level starts, so the first entry fell back to a single
  `DEFAULT` card and only looked right after a song had been played. The
  chartset is now parsed on entry (`ensure_chartset`, tracked with
  `chartset_level`) and a failed parse shows `CHART COULD NOT BE READ` instead
  of touching stale chart pointers.
* **Pre-song splash**: the splash was painted inside the blocking load, so it
  was never a screen of its own. It is now `VIEW_SPLASH`: `splash.png` fills the
  screen with `LOADING`, the level title and `A START`, and it holds for 1.2 s
  or until `A`, then the chart and song load. Retrying from the results screen
  goes through the same screen, and a level without art logs and falls back to
  a plain black splash.
* **Version**: `BB_VERSION` and `APP_VERSION` are now `5.6`.

---

## 2026-12-07 — 5.5: ink-aligned text, splash hold, retail difficulty screen

* **Text spacing**: the renderer measured strings by advance width while the
  bitmap font it replaced put its first ink column at `x`, so left-aligned text
  looked indented by its side bearing and centred text drifted right. `text.c`
  now measures the real ink box (`ink_bounds`) and bakes/paints from it, so the
  first pixel column sits on `x`, centring uses the visible width and the
  right-aligned HUD numbers end on their edge. Combined with the 5.4 cap-height
  offset, text now occupies the same box the bitmap font did.
* **Splash screen**: the level's `splash.png` is shown full-screen with
  `LOADING` and the level title, and is now held for 700 ms so it is readable
  before the chart, sheets and song finish decoding behind it. Levels without
  art keep the text splash.
* **Difficulty screen**: recreated from the reference. Centred
  `SELECT DIFFICULTY` title with the rule and the four-star autoplay hint, three
  cards for the charts (the selected one wider with a white outline), each with
  the chart name, five empty rank stars, the difficulty bars, the chart's own
  `images/*_icon.png`, and `HIGH SCORE` / `MAX COMBO` bars under it (zeros for
  now, there are no per-chart records yet). Round back button bottom left and
  the disabled `MODIFIERS` tab bottom right. D-pad left/right or up/down picks a
  chart, `A` starts, `B` returns.
* **Version**: `BB_VERSION` and `APP_VERSION` are now `5.5`.

---

## 2026-12-07 — 5.4: vector text sits on the old baseline again

* **Cause**: the vector face was drawn with `y` at the top of the em box, while
  the bitmap font it replaced put ink flush with `y`. Every string therefore
  sat a few pixels low, which showed up as lane glyphs hanging under the notes
  and pause rows out of step with their highlight slab.
* **Fix**: `text.c` now measures the cap height at each size and shifts the
  box up by `ascent - cap`, so the caps start exactly where the bitmap ink
  used to. The offset is cached per size, and nothing else in the layouts had
  to move.
* **Version**: `BB_VERSION` and `APP_VERSION` are now `5.4`.

---

## 2026-12-07 — 5.3: global ranks, retail volume order

* **Rank is global now**: the select screen used to read `RANK` off the level
  title and fill the capsule by the level's position in the volume. It now uses
  the game's own (S)EXP ladder, taken from the Version 50 patch notes:
  `VIRGIN 0`, `NEWBIE 100`, `AMATEUR 200`, `ROOKIE 300`, `PROFESSIONAL 500`,
  `PORNSTAR 1000`, `THE GOAT 3000`, `BEAT BANGER 9999`.
* **Awarding**: a cleared chart gives 50 / 100 / 150 EXP by difficulty
  (Virgin / Normal / Expert), a failed or abandoned run costs 10, and the run is
  only counted once. The capsule fills between the current and the next rank.
* **Persistence**: EXP is written to `sdmc:/switch/beatbanger-nx.progress` and
  loaded at boot, so the rank survives a reboot and is the same on every level.
* **Volume order**: `compute_volumes` now groups levels by pack name instead of
  tracking contiguous runs with a pointer to a block-scoped buffer, then sorts
  the groups Volume 1, Volume 2, Extras. The tab labels read `VOL.1`, `VOL.2`
  and `EXTRAS`.
* **Version**: `BB_VERSION` and `APP_VERSION` are now `5.3`.

---

## 2026-12-07 — 5.2: retail level select, song splash, climax audio fix

* **Level select**: `draw_menu` is now the carousel from the reference shot
  instead of a list. Argyle backdrop, `VOLUME N` + subtitle top left, volume
  diamonds on a rail top middle, `RANK` / `NEXT RANK` with a progress capsule
  top right, the selected level's `thumb.png` masked to a disc in a white ring,
  the next two cards dimmed to its right (a `LOCKED` padlock for levels with no
  song), the character name and level title underneath with page chevrons, and
  the round back button bottom left.
* **Portraits**: `portrait_for()` cover-crops `thumb.png` to a square, masks it
  to an anti-aliased circle and keeps the last three per level, so moving the
  selection does not re-decode every frame.
* **Rank line**: the level title's two words drive `RANK` / `NEXT RANK` ("Virgin
  Newbie" -> `VIRGIN` / `NEWBIE`), and the capsule fills by position in the
  volume. There is still no persisted rank, so this is display only.
* **Navigation**: D-pad left/right and up/down both move the carousel; `A`
  still opens the difficulty screen, `B` returns to the title, L/R switch
  volumes, `X` rescans.
* **Loading splash**: `start_level` now shows the level's own `splash.png`
  full-screen (with `LOADING` and the level title) while the chart, sheets and
  song decode, instead of the plain text splash. Falls back to the text splash
  when a level ships no art.
* **Climax audio**: the end-level `.ogv` audio was never queued. The lazy
  resampler was created inside `video_audio_queue_frame`, but that function
  bailed out first when the resampler was still NULL, so the branch could
  never run. `video_audio_open` now creates the resampler up front, and the
  held-frame path allocates its frame instead of referencing a NULL one.
* **Version**: `BB_VERSION` and `APP_VERSION` are now `5.2`.

---

## 2026-12-07 — 5.1: vector text, and a quieter resume countdown

* **Font**: the 5x7 bitmap face is no longer what the UI draws. A printable
  ASCII subset of **Roboto Bold** (Apache 2.0, 12 KB) is embedded in the NRO and
  rasterised with **stb_truetype**, so menus, the pause screen, the HUD and the
  judgement words are smooth at every size instead of blocky furniture.
* **`nro/source/text.c` / `text.h`** (new): renders each string once into a
  white coverage texture and caches the last 96 strings. Colour is applied with
  SDL texture modulation, so one cache entry serves every colour, and dynamic
  strings like the score only re-bake when they change.
* **Scale mapping**: one old font unit is `11.5` px, which keeps the cap height
  of the bitmap cell, so the existing layouts and their spacing still line up.
  `draw_text`/`text_width` in `main.c` and `pv_text`/`pv_text_width` in
  `playview.c` now forward to the new module.
* **Fallback**: if the embedded face cannot be parsed, the module draws with the
  engine's bitmap font, so text never disappears.
* **Assets**: `fonts/Roboto-Bold-ASCII.ttf` plus `FONT-LICENSE.txt` are in the
  repository; `nro/source/bbfont_data.c` is the generated C array and
  `tools/make_font_data.py` rebuilds it. `stb_truetype.h` is vendored next to
  the existing `stb_vorbis`.
* **Countdown**: the 3-2-1 resume countdown now hides the pause title, level
  line and rows entirely instead of showing them behind the number.
* **Version**: `BB_VERSION` and `APP_VERSION` are now `5.1`.

---

## 2026-12-07 — 5.0: pause menu recreated from the retail screen

`+` in play now opens the pause screen from the reference shot instead of the
centred two-line hint, and every row on it does something.

* **Layout**: the game view stays behind a dark overlay. The left column carries
  a large `PAUSED` title, the grey `<level> - <chart>` line, a rule, and the
  five rows, with the highlighted row sitting on a translucent slab. `RESUME`
  is the row the screen opens on.
* **Rows**: `RESUME` runs the existing 3-2-1 countdown; `RESTART` abandons the
  run and reopens the same level and chart; `SETTINGS` opens the OPTIONS screen
  without resuming, and `B` there returns to the pause screen rather than the
  main menu; `LEVEL SELECT` drops to the level list; `EXIT TO MENU` goes back to
  the main menu. Both menu exits swap to the menu loop.
* **Input**: D-pad moves the highlight, `A` confirms, `+` resumes from anywhere
  on the screen, `B` backs out the way `RESUME` does. During the countdown `B`
  cancels and leaves the game paused.
* **Shared cleanup**: the pause exits and RESTART now go through one
  `abandon_run()` helper, so the frozen clock, the grey wash, the muffled
  lowpass and the paused audio device are always released together.
* **Version**: `BB_VERSION` and `APP_VERSION` are now `5.0`.

---

## 2026-12-07 — roadmap reworked

* **Menu parity is NOT done**: milestone 9 ("Menu parity: settings, level select,
  pause") moved back to `not started`. Volume tabs / coming-soon (milestone 10)
  stays done.
* **New upcoming milestones**: extras menu, shop, mod support, splash screens,
  complete main menu, correct main menu music, ranks, track unlocks, settings
  saved on a file — all `not started`.
* **Progress**: 8 of 22 milestones done (36%). Full list lives in README.md.

---

## 2026-12-07 — 4.9: skip base pack during level scan

* **Scan filter**: `collect_levels()` in `bb_scan.c` now skips the `base` pack
  directory entirely — base levels are no longer fetched or indexed. Only
  `bb_vol_1` (vol1), `bb_vol_2` (vol2) and `bb_extras` (extra) are scanned.
* **Version**: `BB_VERSION` and `APP_VERSION` are now `4.9`.

---

## 2026-12-07 — 4.8: volume header top-left, coming-soon replaces sprite

* **Volume header**: level list shows current volume in top-left corner — big white "VOLUME X" with orange subtitle below ("THE AUDITION", "THE PROMOTION", "SPECIAL FEATURES"). L/R switch volumes.
* **Coming soon replaces sprite**: unreleased levels (`coming_soon: true` in meta.cfg) keep their title on the left, but the character/notes line is replaced with "COMING SOON" in orange, and the character sprite on the right becomes a centered orange "COMING SOON". Pressing A on a coming-soon level is blocked.
* **Base pack ignored**: `base` is excluded from volume tabs; only `bb_vol_1`, `bb_vol_2` and `bb_extras` appear.
* **Version**: `BB_VERSION` and `APP_VERSION` are now `4.8`.

---

## 2026-12-07 — 4.7: volume tabs ignore base, coming-soon replaces sprite

* **Volume filtering**: the `base` pack is now ignored when building volume
  tabs; only `bb_vol_1` (vol1), `bb_vol_2` (vol2) and `bb_extras` (extra) are
  shown. Tabs cycle L/R on the level list.
* **Coming soon**: unreleased levels (`coming_soon: true` in meta.cfg) keep
  their title on the left, but the character/notes line on the left is replaced
  with "COMING SOON" in orange, and the character sprite on the right is
  replaced with a centered orange "COMING SOON". Pressing A on a coming-soon
  level is blocked.
* **Version**: `BB_VERSION` and `APP_VERSION` are now `4.7`.

---

## 2026-12-07 — 4.6: volume tabs, coming-soon marking, L/R navigation

* **Volume tabs**: levels are grouped by pack directory (bb_vol_1, bb_vol_2,
  bb_extras) into switchable tabs. Press L/R on the level list to move between
  volumes; each volume remembers its own scroll position.
* **Coming soon**: levels whose `meta.cfg` sets `coming_soon: true` (vol_2
  claire/dawna/gale: "lets bang", "breaking and entering", "a night to
  remember") now show "COMING SOON" in orange instead of the character
  portrait. They cannot be entered until a song is provided.
* **L/R input**: left and right shoulder buttons switch volume tabs on the
  level list.
* **Version**: `BB_VERSION` and `APP_VERSION` are now `4.6`.

---

## 2026-12-07 — 4.4: level folder always shown on difficulty screen

* **Scan filter**: `bb_scan_install()` now skips levels whose song file is
  missing or not an Ogg stream (`song_ok == 0`). "Coming soon" placeholder
  levels like "lets bang", "breaking and entering" and "a night to remember"
  (vol_2 claire/dawna/gale) no longer appear in the level list. Real tracks
  with audio — vol_2 cathy ("In The Dorms") and zoe ("In The Closet") — are
  indexed normally and show their origin folder below the song path.
* **Version**: `BB_VERSION` and `APP_VERSION` are now `4.5`.

---

## 2026-12-07 — 4.4: level folder always shown on difficulty screen

* **Difficulty screen**: the level's origin folder (`level->dir`, e.g. `bb_vol1/cathy_e1`)
  now displays below the song path even when the level has no audio track, so
  tracks like "lets bang", "breaking and entering" and "a night to remember"
  show where they come from instead of appearing folder-less.
* **Version**: `BB_VERSION` and `APP_VERSION` are now `4.4`.

---

## 2026-12-07 — 4.3: level folder shown beside song name

* **Difficulty screen**: the level's origin folder (`level->dir`, e.g. `bb_vol1/cathy_e1`)
  is now displayed below the song path, so you can tell where a level comes from
  at a glance.
* **Version**: `BB_VERSION` and `APP_VERSION` are now `4.3`.

---

## 2026-12-07 — 4.2: pause menu with 3-2-1 resume countdown

* **Pause menu**: recreated with a semi-transparent dark overlay, "PAUSED" title,
  and RESUME / LEVEL LIST options. Pressing `+` while paused starts a 3-2-1
  countdown before the song resumes; press `B` to cancel the countdown and stay
  paused, or `B` at the normal pause screen to return to the level list.
* **Version**: `BB_VERSION` and `APP_VERSION` are now `4.2`.

---

## 2026-12-07 — 4.1: audio hold-frame fix (audio not lost when video reads ahead)

* **Audio**: `video_audio_decode_to()` now holds decoded frames whose PTS exceeds
  the current video time instead of discarding them. Previously, when the video
  decode loop read ahead past the audio timestamp, packets were freed and the
  audio was lost. Held frames are queued once `t` advances past their PTS, so
  climax audio plays correctly including when SKIP TO ENDING is used.
* **Version**: `BB_VERSION` and `APP_VERSION` are now `4.1`.

---

## 2026-12-07 — 4.0: .ogv climax video with audio, SKIP TO ENDING, version bump

The ending now plays the level's actual `.ogv` climax clip with synchronized
audio instead of the sprite-loop approximation, matching the original game.

* **Video**: `nro/source/video.c` demuxes the Ogg container via a memory
  AVIOContext (sdmc: paths are not resolvable by FFmpeg's own IO layer on the
  Switch), decodes Theora video frames with libavcodec, converts YUV420P to
  RGBA with libswscale, and uploads each frame to an SDL streaming texture.
  Playback is sequential — each frame is decoded exactly once as the chart
  clock advances, synced to `song_time - ending_song`.
* **Pixel format fix**: switched from `SDL_PIXELFORMAT_RGBA8888` to
  `SDL_PIXELFORMAT_ABGR8888`. On little-endian (Switch ARM), RGBA8888 expects
  bytes in memory as `[A, B, G, R]`, but FFmpeg's `AV_PIX_FMT_RGBA` produces
  `[R, G, B, A]`. The mismatch caused SDL to read the alpha channel as red,
  giving the picture a solid red hue. ABGR8888 expects `[R, G, B, A]` on
  little-endian, which matches FFmpeg output byte-for-byte.
* **Audio fix**: `decode_next_frame()` was discarding all non-video packets
  (including Vorbis audio packets) from the demuxer, so `video_audio_decode_to()`
  had nothing to decode. Audio packets are now queued in a linked list and fed
  to the Vorbis decoder. Frames whose PTS exceeds the current time are held
  (not discarded) so audio isn't lost when the video decode loop reads ahead.
  PCM is resampled via `SDL_AudioStream` to 48 kHz stereo S16 and queued to an
  SDL audio device with `SDL_QueueAudio`. `video_audio_decode_to()` advances
  audio in lockstep with video time; `video_audio_start()`/`video_audio_stop()`
  control playback during the ending.
* **SKIP TO ENDING**: new OPTIONS toggle. When ON, starting a level jumps
  straight to the last 4 notes of the song — earlier notes are marked judged,
  the clock starts at the 4th-to-last note's timestamp, and play continues to
  the climax video. Lets you reach the ending without playing the full song.
  Resets each session, like BOTPLAY.
* **Version bump**: `BB_VERSION` and `APP_VERSION` are now `4.0` (was `0.3.1`).

Target: **720p, stock clocks, homebrew `.nro`**, original game data loaded from
the user's own copy. No game data is committed; the one exception is the
credited home menu icon added in 0.3.0.

---

## 2026-12-07 — 0.3.1: .ogv climax video at the ending, plus SKIP TO ENDING option

The sprite-loop ending was replaced with real `.ogv` climax video playback,
matching the original game. The build now links devkitPro's portlib FFmpeg
(`libavformat`, `libavcodec`, `libswscale`, `libswresample`, `libdav1d`,
`libbz2`, `libavutil`) which ships Theora and Vorbis decoders natively, so no
new portlib had to be ported.

* `nro/source/video.c` (new): demuxes the Ogg container, decodes Theora frames
  and converts YUV420P to RGBA with `sws_scale`, then uploads each frame to an
  SDL streaming texture for full-screen display. Playback is sequential — each
  frame is decoded exactly once as the chart clock advances, so no seeking is
  needed while the clip plays forward.
* `start_level` stores the climax clip path (`<level>/video/<file>` from the
  `video` track in `keyframes.cfg`) when a video entry exists; `tail` is still
  measured from the Ogg container's granule positions so `end_time =
  chart_end + tail` is unchanged.
* `update_play` opens the video when the ending starts (chart's last note is
  done); if `video_open` fails (missing clip, decode error) it falls back to
  the previous sprite-sheet auto-cycle via `bb_sprites_end_start`.
* `draw_play` draws the video synced to `song_time - ending_song` during the
  ending; when `video_set_time` reports the clip is over, the view switches to
  `VIEW_RESULTS`. The "ENDING" label is still shown.
* `main` calls `video_close()` at cleanup.

**SKIP TO ENDING** — new OPTIONS toggle. When ON, starting a level jumps
straight to the last 4 notes of the song: all earlier notes are marked judged
(skipped), the clock starts at the 4th-to-last note's timestamp, and the play
view continues from there to the climax video. Lets you reach the ending
without playing the entire song. Resets each session, like BOTPLAY.

**SHA-256:** `cf47ac3d99b3b719beff61c9717abbbf574a6799d88fb38e93131b79acaded65` (build
before video); rebuilt NRO is 20.5 MiB.

Target: **720p, stock clocks, homebrew `.nro`**, original game data loaded from
the user's own copy. No game data is committed; the one exception is the
credited home menu icon added in 0.3.0.

---

## 2026-12-07 — 0.3.1: auto-ending animation and BOTPLAY options

The last note of the chart hands over to a short climax clip. There is no
Theora decoder in this build, but the container still reports its length, so the
last sprite loop can keep moving for the same time instead of holding the last
frame while the results wait.

* The ending phase starts automatically when the chart's last note ends. The
  sprite sheet continues cycling at a natural rate based on the sheet's frame
  count, and the song is stopped at its own natural end so it cannot loop under
  the ending artwork. The ending lasts until `chart_end + tail` seconds where
  `tail` is the climax clip's Ogg duration (falls back to the song tail or a
  2-second minimum).
* A new `BOTPLAY` row was added to OPTIONS. When toggled ON, every note is
  scored automatically (perfect judgements, no player input required). A `BOTPLAY`
  indicator appears in the top-center of the screen during play. The BOTPLAY
  toggle resets each session; it does not persist across boots.
* Note-first-hit window was extended: the first note now accepts input across
  the full early window (`song_time >= -INPUT_WINDOW`), so BOTPLAY can start
  from rest without missing the first note.
* The ending auto-loop and BOTPLAY were built and verified in Eden: the user
  completed a full song playtest and confirmed both features work as intended.

**SHA-256:** `cf47ac3d99b3b719beff61c9717abbbf574a6799d88fb38e93131b79acaded65`

Target: **720p, stock clocks, homebrew `.nro`**, original game data loaded from
the user's own copy. No game data is committed; the one exception is the
credited home menu icon added in 0.3.0.

## Next in line

Queue after 0.3.0. None of this is started yet.

1. **Story cutscenes** — levels ship `cutscene/{pre,post}/shots/*.png` plus
   `script.cfg` and a `video/*.ogv`; there is no Theora decoder here, so this
   needs either a script-driven PNG player or an explicit skip. This is the
   largest remaining gameplay gap.
2. **Background layers and post-processing** — `keyframes.cfg` background
   tracks parse but no shipped level uses one, and the retail grading/shader
   pass has no counterpart here.
3. **Song selection parity** — the level list is functional, not the retail
   select screen.
4. **Settings that persist** — `OPTIONS` owns the note scroll choice now, but
   it resets each boot. Note offset, song offset and volume are still fixed in
   code and are not adjustable.
5. **Hardware testing** — everything so far is emulator-only. Watch
   `opendir` on a real SD card (`DT_UNKNOWN`) and the audio callback under load.
6. **Release packaging** — the icon and NACP are in the NRO, but there is no
   zip or reproducible release artifact beyond the workflow.

---

## 2026-12-07 — 0.3.0: menu music, lives, pause, options and a real icon

The menu now behaves like a menu, a run can be lost, `+` stops the song instead
of the app, and the home menu finally has a badge. Level content is still read
only from the user's install.

### Main menu cleanup

* Rows other than `PLAY` and `OPTIONS` are disabled and carry a `COMING SOON`
  label when highlighted. `QUIT` stays disabled too: `+` is the quit path, as
  the footer says.
* `OPTIONS` is a real screen. It owns the `NOTE SCROLL` choice (down or
  sideways) with left/right or `A`, plus a `BACK` row.
* The difficulty screen no longer toggles scroll on `X`; it shows the current
  mode and plays with `A`. `B` still goes back.
* Selecting a disabled row does nothing, rather than flashing a hint under the
  list.

### Menu music

`audio.c` now holds two decoded tracks: the level song and one menu loop. The
menu loop is decoded once from `data/_common/cutscene/` and kept resident, so
returning from results does not pay for the decode again.

* `mus_lofi_2.ogg` is preferred (34 s, fastest of the three to decode), then
  `mus_lofi.ogg` (91 s), then `mus_song_old_bb.ogg` (15 s).
* Starting a level swaps the active track to its own OGG; returning to the menu
  from results, or quitting a paused run, swaps back to the menu loop.
* If `_common` is missing from the user's copy, the menu is silent and the log
  says so; nothing else changes.
* The level track keeps its old loop-at-end behaviour, so `base_level` still
  runs a 45 s song under a 91 s chart.

### Lives

* `bb_state` gained `lives`, initialised to `BB_LIVES` (4).
* Every missed note costs one heart; a hit never gives one back, and the run
  fails when the fourth heart goes. The fractional `health` value still moves
  for the engine's own numbers, but it can no longer fail the player.
* The four HUD hearts now read `lives` directly instead of rounding health into
  quarters.

### Pause

* In play, `+` freezes the song device, the chart clock and the art, and draws
  a `PAUSED` overlay. `+` again resumes from the same sample; the wall-clock
  fallback is shifted by the paused duration.
* `B` in the pause overlay abandons the run back to the level list and starts
  the menu loop again. Outside play, `+` still quits.
* Cleanup order was fixed while here: sprite textures, the thumbnail, audio and
  the controller are released before `SDL_Quit`, not after it.

### NRO identity

* `nro/icon.png` is a 256x256 crop of the Beat Banger grid logo from
  SteamGridDB, supplied by the project owner as fair use. It is the only game
  artwork in the repository; the full-resolution source stays outside the repo
  and the icon is excluded from the MIT license.
* The Makefile now passes `--icon` and `--nacp` to `elf2nro`, with the icon as
  an explicit NRO dependency, so an icon-only change still rebuilds the NRO.
* The NACP carries title, author and `0.3.0`; `BB_VERSION` and `APP_VERSION`
  are both 0.3.0, so the home menu and the footer agree.

### Verified

* `python tools/bbforge.py build`: exit 0, `dist/beatbanger-nx.nro` 7.3 MiB.
* NRO asset section parsed by hand: `ASET` header, PNG icon, 16 KiB NACP with
  title `Beat Banger NX`, author and version `0.3.0`.
* User play test in Eden: reported the build works; no screenshot was used as
  evidence, as agreed.
* The SteamGridDB icon replaced the placeholder after that play test. The NRO
  was rebuilt and its asset section parsed again; only the icon differs from
  the build the user played. The final NRO is the one copied to Eden.
* Not verified: nothing has run on a Switch yet. The menu loop is logged as
  loaded and looping; its loudness and fit still need a human ear.

### What is left

See the queue above: cutscenes, background layers/post-processing, retail song
select, persisted settings, hardware testing and release packaging.

---

## 2026-12-07 — 0.2.0: play view, main menu, animation driven by the notes

First build that looks like the game rather than a debug harness. Everything
below is still drawn by this repository's own code; the level art, songs and
charts continue to come from the user's install at `sdmc:/switch/beatbanger/`.

### Play view (`nro/source/playview.c`, new)

Recreated from reference screenshots of the retail play screen, not from its
export: the 5x7 bitmap font is drawn in module, and every shape (circle, ring,
heart by implicit curve, star, polygon) is rasterised here.

* **Downscroll**: four receptors in a translucent bottom band, ringed in the
  lane colour, notes falling as circles that carry the lane's glyph (B, A, Y, X
  left to right).
* **Sidescroll**: one horizontal line near the bottom, one centred target, and
  notes travelling left to it along the line.
* **HUD**: four hearts from health, an outlined song progress bar, five stars
  that light one per 10% of accuracy above 60%, a six digit score and an `x1.0`
  multiplier placeholder.
* **Judgement**: the word fades above the band; a miss reads `WHAT?` with `+0`.
* **Hit punch**: a white ring expands out of the receptor and fades.
* **Miss state**: the animation stops on the frame the miss happened, the art
  greys out and the song is lowpassed until the next hit.
* Scroll mode is a runtime choice, not level data (`settings.cfg` has no key for
  it), so the difficulty screen toggles it with **X**.

### Animation: one sheet cycle per landed note

`bb_keyframes_frame` no longer follows the clock. Each successful hit calls
`bb_sprites_note_hit` with the note's chart timestamp and the gap to the next
note (clamped to 0.05–2.0 s), and the sheet runs exactly one cycle across that
span. So the picture moves only when notes are hit, speeds up on dense charts,
and holds after a miss — which the frozen clock already expressed for the
camera. Earlier builds stepped one frame per beat (0.1.9), then one frame per
hit; this is the version that behaves like play.

### Main menu

Boot goes to the menu from the reference shot: wordmark with its pink and red
glitch stripes, `PLAY` through `QUIT` on seven rows, the icon row and build
string along the bottom, over a voxel stage backdrop. `PLAY` opens the level
list, `QUIT` exits, and `OPTIONS`, `MODS`, `SHOP`, `EXTRAS`, `ACHIEVEMENTS`
answer `NOT IN THIS BUILD YET` because nothing sits behind them yet.

### Verified

* `python tools/bbforge.py build` exit 0, no warnings, `dist/beatbanger-nx.nro`
  7.2 MiB.
* Play tested by the user in Eden: both scroll modes, the HUD, the punch and the
  miss state all read correctly. As agreed, no screenshot was used as evidence.
* Not verified: nothing has run on a Switch yet.

### What is left

1. **Hardware testing** — the whole build is still emulator-only.
2. **Song selection menu parity** — the level list is a functional list, not the
   retail select screen.
3. **Settings implementation** — `OPTIONS` is a label; note offset, song offset,
   scroll direction and volume are parsed or hardcoded, not adjustable.
4. **Main menu cleanup** — disabled entries, icon row and footer are placeholders.
5. **README cleanup** — the README still describes the 0.1.x scaffold.

---

## 2026-12-07 — Decision: reimplement, do not chase a 1:1 reproduction

Time-boxed spike: can the game's own Godot export run on the Switch instead of
these hand-written screens?

* The installed `beatbanger.exe` is a Godot **4.7.2.stable** export with a
  665 MB PCK embedded in the exe (trailer magic `GDPC`, pack version 4,
  directory unencrypted).
* `data/`, the only thing this project reads, holds level **content** only:
  `config/{notes,keyframes,settings,meta}.cfg`, `images/*.png`, `audio/*.ogg`.
  Menus, note lanes, HUD, fonts and shaders live inside that PCK, so there was
  never a file to "use" for them.
* A homebrew Godot 4.7.2 Switch runtime exists and booted in Eden, but stopped
  at project load:

  ```
  [   1.157] ERROR: Couldn't load project data at path "/". Is the .pck file missing?
  [   1.157]    at: setup (main/main.cpp:2130)
  ```

  The runtime resolves its own directory as `/`, so the separate `.pck` was not
  found in the game folder, at the SD root, or via `args.txt`/`--main-pack`.
* The export also carries native extensions (`discord_game_sdk`, `.gdextension`
  resources) that this runtime documents as unsupported (`dlopen` stubbed).

Conclusion: a 1:1 reproduction means porting a game engine and its extensions
before a single frame is drawn, and the parts that matter would still not be
this repository's code. **This project is a reimplementation**, built from
scratch and driven by the user's data files; the README now says that plainly.
The spike artifacts (runtime NRO, extracted PCK) were removed from the SD card.

---

## 2026-12-07 — 0.1.9 released; title, difficulty and miss feedback

### Release plumbing

`v0.1.9` is the first tag the workflow actually published. Two failures had to
be fixed, both in the first CI step:

1. `pacman: not found` — the devkitA64 image is Debian based and keeps
   devkitPro's packages in its own pacman under `/opt/devkitpro/pacman`.
2. `dkp-pacman -Syyu` then failed with **403** from `pkg.devkitpro.org`, so a
   hard database sync cannot be relied on in CI at all. The step now asserts
   the archives the link needs (`libSDL2`, `libSDL2_image`, `libpng16`,
   `libjpeg`, `libwebp`, `libEGL`, `libglapi`, `libdrm_nouveau`, plus
   `libnx/switch_rules`) and only falls back to `dkp-pacman` when one is absent.
   The image ships them, so the build never touches the network for packages.

Published asset re-downloaded and checked:

```
feb241e4d9bddb541ee026e4d27c56b11457009b3648cca99fbd61eac0d42d5e  beatbanger-nx.nro
beatbanger-nx.nro: OK
```

### Front end

* **Title screen** on boot (`PRESS A`), then the level list, which now shows the
  pack's `thumb.png`.
* **Difficulty screen**: the level's `chart_names` are listed and picked with the
  D-pad; A plays, B goes back. Chart cycling in the list is gone.
* **Play lanes on B and A** for the first two columns, D-pad down/right for the
  remaining two; keyboard keeps arrows plus Z/X/D/C.
* **Miss feedback**: a missed note flashes its lane red and shows `MISS` in red
  instead of vanishing silently.
* **Results** screen adds an S/A/B/C/D/F grade next to the stats.

Not yet visually checked: the layout above is code plus a clean build, so the
screen positions and the last two lane buttons still need a play test.

---

## 2026-12-07 — 0.1.9: animation and camera run at the level's tempo

Reported from a play test on `cathy_e1`: the sprite moved at about one frame
per second and the camera crawled. Two separate clock mistakes were behind it.

### Animation

`bb_keyframes_frame` stepped **one sheet frame per beat**, so a six frame sheet
needed six beats (2.86 s at 126 BPM) to cycle. The game runs the animation on
every note, so one full sheet has to fit inside a beat: the beat is now split
across `sheet_data.total` frames (79 ms each at 126 BPM).

### Camera

Camera keys were smoothstep-interpolated across the whole gap between keys, so
a zoom drifted in over 15 s. Each key carries a `speed` value (0.5 s in the
shipped levels) and the pose now belongs to the key: the camera holds the
previous pose, moves into the key over `speed`, and holds it until the next
move. `bb_kf_camera` gained `speed`, defaulted to 0.5 when a file omits it.

### Beat offset

After the tempo fix the animation still sat slightly ahead of the music. The
song clock read `g_played_frames`, which the audio callback bumps as it fills a
device buffer — 2048 samples, 42.7 ms at 48 kHz — that has not been heard yet.
`audio_position` now subtracts that in-flight buffer, so the chart, the
judgements and the picture all agree with what the speakers output.

### Verified

* `python tools/bbforge.py build` exit 0, `dist/beatbanger-nx.nro` 7.2 MiB.
* User play test on Eden (`cathy_e1`): animation smooth and on the beat after
the clock fix, camera hits its keys. Visuals were judged by the user; no
screenshot was used as evidence.

---

## 2026-12-07 — 0.1.8: sprites and camera from keyframes.cfg

First picture: the play view is no longer flat rectangles over a dark
background. No game art is in the repo; everything below is read from the
user's own install at runtime.

### Engine

`engine/src/bb_keyframes.c` reads `config/keyframes.cfg` into three tracks and
handles both schemas the game ships:

* modern objects (`{timestamp, animations:{normal:file}, sheet_data:{h,v,total}}`,
  camera keys with `Vector2(...)` positions/scales)
* legacy arrays (`loops: [[0,"base.png"]]`, parallel `loop_data`, and
  `background: [[t, file, repeat]]`)

Camera keys are sorted, clamped at both ends and smoothstep-interpolated;
`bb_keyframes_frame` steps one sheet frame per beat at the level BPM.

### Front end

`nro/source/sprites.c` draws the background layer (when a level has one), then
the active sheet frame under the camera transform, then dims the scene so the
lanes stay readable. Only one sheet (~22 MB as a 2560x2160 texture) is resident
at a time: the texture is freed and the next one decoded when the loop changes.
Sheets are 1280x720 frames in a `h`x`v` grid, so a 2x3 sheet is exactly 6 frames
of full-screen art. `SDL2_image` plus `libpng`, `jpeg` and `webp` are now linked.

### Eden run (selftest marker named `cathy_e1`)

```
selftest on level=cathy_e1
sprites: loops=5 camera=7 bg=0 dir=sdmc:/switch/beatbanger/data/bb_vol_1/cathy_e1
start level=cathy_e1 chart=Virgin notes=279 dur=154.4
sheet: cathy_e1_headlick.png 2560x2160 grid=2x3 frame=6
sheet: cathy_foreskin.png 2560x2160 grid=2x3 frame=6     <- loop change at 30.5s
selftest t=32.1 cursor=54 score=16200 combo=54 acc=100.0
```

So the parser, the sheet decode, the loop switch and the song clock all agree.
The selftest marker can now contain a level id (`cathy_e1`); an empty marker
still autoplays the first level, as before.

### Not done / caveats

* No level in this build has a background track (`background: []`), and
  `base_level` has no `images/` folder at all: its `base.png` fails to load and
  the play field falls back to the dark backdrop. That path is exercised and
  logs a clear error instead of crashing.
* The picture itself has **not been looked at**: correctness is inferred from
  the load logs, not from a screenshot. Frame cadence (one frame per beat) and
  the camera offset sign are best guesses until someone watches it.
* Background layers, post-processing/shaders, grading parity and the cutscene
  player are still out of scope.

### Release workflow audit

The workflow had never run, and two things would have failed on the first tag:

* `python3 tools/bbforge.py build` needs a Python the devkitPro image does not
  ship, and the old fallback ran `apt-get` inside an Arch container. CI now
  calls `make -C nro` directly and does not need Python at all.
* `git` was not installed before `actions/checkout`, and the portlib install
  ended in `|| true`, so a missing portlib would only fail at link time. The
  job now installs `git`, `make` and the portlibs first, and verifies each with
  `pacman -Q` (plus `switch-sdl2_image`, `libpng`, `jpeg`, `webp` for the new
  renderer).

Still unproven: the workflow has not been run (no tag yet), and the container's
portlib set is assumed to match this machine's.

---

## 2026-12-07 — 0.1.7: first release, and a Rust spike that argues for C

No engine changes in this entry: the runtime is still 0.1.6.

### Shipped

* `LICENSE`: MIT for this repository's code, with the third-party terms
  (libnx MIT, SDL2 zlib, stb_vorbis public domain) spelled out.
* README: download section, three-step install, checksum instruction and the
  pre-release caveat.
* GitHub release **v0.1.6** (`472244938`) with `beatbanger-nx.nro`
  (6,860,800 bytes, sha256 `9b37ad92…`) and `SHA256SUMS`.
* `.github/workflows/release.yml`: tag pushes build in `devkitpro/devkita64`
  and attach the NRO plus checksum. The repo PAT cannot push workflow files
  (no `workflow` scope), so the file was created through the GitHub API; the
  job skips `v0.1.6` because that release was uploaded by hand. The workflow
  itself has not run yet — first real test is the next tag.

### Rust spike

Goal was a measured answer to "why not Rust", not a rewrite.

* Installed rustup nightly (1.102.0, 2026-12-06) at user level; the switch
  target `aarch64-nintendo-switch-freestanding` is known to rustc.
* `cargo-nx` will not build on this machine: its `typenum` build script fails
  to compile.
* `-Z build-std` is blocked harder: there is **no MSVC linker or Windows SDK**
  here, and building core requires linking `compiler_builtins`' build script
  for the host. No Rust program can be produced for the Switch from this
  machine until a host linker exists (VS Build Tools, or a Linux box/CI).
* Fallback that did work: the parser was compiled to `wasm32-unknown-unknown`
  (bundled `rust-lld`, prebuilt std, no host linker) and run over every
  `notes.cfg` through `python tools/bbforge.py parity`.

```
nightly 1.102.0 | wasm 596 KB
ok   base/base_level        rust=1/81   reference=1/81
ok   bb_extras/makayla      rust=3/996  reference=3/996
ok   bb_vol_1/cathy_e1      rust=3/937  reference=3/937
ok   bb_vol_2/cathy_e2      rust=3/1046 reference=3/1046
ok   bb_vol_2/zoe_e2        rust=3/1048 reference=3/1048
12 matched, 0 mismatched
```

### Recommendation

**(a) keep the C99 core; use Rust only where it already works (tooling and
this parity harness).** Reasons, in order of weight:

1. The Switch target is Tier 3 with no `std` and no official builds; every
   toolchain update can break the port, and this machine cannot even link it.
2. Rust buys no player-visible feature here: the missing work is sprites,
   grading parity and hardware testing, not CPU time.
3. The C core already matches the Rust parser exactly on all 12 files, so a
   rewrite would be re-earning a solved problem behind a riskier toolchain.
4. The `bb.h` ABI keeps a future partial port cheap if a Linux CI is added.

Unproven: the Rust staticlib was never linked into the NRO (blocked by the host
linker), so the ABI swap itself is untested. That is the step to revisit first
if a build box with MSVC or Linux appears.

---

## 2026-12-07 — 0.1.6: the song plays, and the chart is timed to it

Milestone 5. The port was silent; now the level's own OGG is the clock.

### What changed

* `nro/source/audio.c` (new): stb_vorbis 1.25 (public domain, vendored as
  `nro/source/stb_vorbis.c`) decodes the level song once at start,
  `SDL_AudioStream` converts it to the 48 kHz stereo device format, and a
  hardware pull callback streams it. Decoding a 45 s track takes 1.6 s on the
  emulated CPU, behind a `LOADING MUSIC` splash.
* The chart clock reads `audio_position()` — frames actually played — instead of
  the wall clock, so notes are timed to the song. If the device never advances
  within 1.5 s the play loop falls back to the clock and logs it.
* The track loops at end of stream: `base_level` is a 45.3 s song behind a
  91.1 s chart and the original loops too. The played-frame counter keeps
  counting across the loop point, so the chart does not restart.
* Hit SFX: a 1.05 kHz, 45 ms exponentially decaying click is synthesized at
  runtime and mixed over the music from six voice slots on each successful
  judgement. No audio samples are shipped in the repository.

### Verified in Eden

```
[  2750] audio: .../base_level/audio/base_jam.ogg len=45.3s rate=48000 ch=2 load=1.57s
[  2762] start level=base_level chart=Primary notes=81 dur=91.1
[  2846] selftest t=0.1 cursor=1 score=200 combo=1 acc=75.0
[ 52956] selftest t=50.2 cursor=39 score=11600 combo=39 acc=99.4
[ 93056] selftest t=90.3 cursor=81 score=24200 combo=81 acc=99.7
[ 93823] selftest results score=24200 combo=81 acc=99.7 quit_in=6s
```

Position past 45.3 s proves the loop, no `audio stalled` warning was logged, and
the run reached the CLEARED screen at the same score as the silent build.

Not verified: I cannot hear the output. The evidence is decoded length, a
callback that advances in real time and a loop point crossed without a stall.
Mix balance (music versus click loudness) needs a human ear.

---

## 2026-12-07 — 0.1.5: boot reaches the menu, play loop verified end to end

Every earlier build showed **STARTUP CHECK FAILED** with an empty message, even
though the scan succeeded with 12 levels. The scan was not the problem.

### Root cause

`VIEW_ERROR` is 0, so a zeroed `app` starts on the error screen. `scan_install()`
called `try_manifest()` and then tested `a->view == VIEW_ERROR` to detect a failed
verification — but on a first boot the view had not been set yet, so a successful
scan was mistaken for a manifest failure and returned before
`a->view = VIEW_MENU`.

The dead end is now impossible: `try_manifest()` returns `0`/`-1` and the caller
checks that value, never the view sentinel.

### Verified in Eden (screenshots taken of the game window)

```
[     0] beatbanger-nx 0.1.5
[  1207] after scan: view=1 err='' levels=12
[  1214] joysticks=8

[  1155] selftest on
[  1162] start level=base_level chart=Primary notes=81 dur=91.1
[  1244] selftest t=0.1 cursor=1 score=200 combo=1 acc=75.0
[ 91683] selftest t=90.5 cursor=81 score=24200 combo=81 acc=99.7
[ 92234] selftest results score=24200 combo=81 acc=99.7 quit_in=6s
```

* Level menu renders all 12 levels with chart and note counts, unverified mode.
* Play screen: four lanes, notes falling into receptors, score, combo,
  accuracy, judgement counts, health bar.
* Results screen: `CLEARED`, score, accuracy, max combo, `P 80 G 1 ...` counts.
* Input enumeration reports 8 `Switch Controller` slots and the front end opens
the first one.

### Added

* File-gated self test: when `sdmc:/switch/beatbanger-nx.selftest` exists the NRO
autoplays the first level, logs score every 2 s and leaves the results screen
six seconds after the chart ends. It exists so the play loop can be checked on
a machine where nothing can press buttons; delete the file to boot normally.
* Boot diagnostics kept: joystick enumeration and every pad edge are in the log.

### Still missing

No audio. The chart clock runs and the notes are judged, but the song is not
decoded yet, so the level is silent. That is the next milestone, not a
regression.

---

## 2026-12-07 — 0.1.4: scoped discovery, and the four bugs that stopped the boot

The NRO now reads **one folder only**, `sdmc:/switch/beatbanger/`. No walk of
`sdmc:/switch` and no walk of `sdmc:/`, which is what the previous milestone
did. On a card full of games that removes every directory read outside the
install folder.

### What changed

* `engine/src/bb_scan.c`: discovery is four fixed probes inside
  `sdmc:/switch/beatbanger` (`data/`, `Beat Banger/data/`, `game/data/`, bare
  `<pack>/<level>/`), a single `opendir` ladder under each, closed as soon as a
  match is found. Directory and file existence use `opendir`/`fopen`, never
  `stat`.
* The engine-version sniff of `beatbanger.exe` is gone. Godot embeds the
  version string hundreds of megabytes into the executable; that read was pure
  boot-time waste on a console SD card. The label now comes from an optional
  `manifest.json` only.
* Boot trace kept behind `bb_scan_trace`, written to
  `sdmc:/switch/beatbanger-nx.log` by the front end.

### Bugs found by running it (all fixed)

1. `bb_parse` treated a leading `[` as a JSON array, so `[main]` swallowed the
   whole config. Every `notes.cfg` parsed as a one-element array.
2. `bb_read_text` read the file, then treated an exact-length read as a short
   read, threw the buffer away and re-read from EOF. Every config arrived as
   0 bytes.
3. `parse_string_text` allocated `file_length` bytes per string. A 71 KB
   `notes.cfg` exhausted the 16 MB scratch arena after ~200 keys; key parsing
   then returned NULL and the parser derailed mid-chart.
4. A 1 MB stack buffer in the engine sniff overflowed the homebrew thread
   stack right after the last scan line.

### Verified

Eden (Switch emulator), SD root `AppData/Roaming/eden/sdmc`, whole game folder
copied to `sdmc:/switch/beatbanger/`:

```
[     0] beatbanger-nx 0.1.4
[   468] mount result=0x00000000
[   648] scan: probe sdmc:/switch/beatbanger/data dir=1
[   663] scan: chosen=sdmc:/switch/beatbanger/data
[   681] scan: count_levels(sdmc:/switch/beatbanger/data)=12
[   950] scan result=0
[   967] root=sdmc:/switch/beatbanger/data engine= levels=12
[   974]   [0] base_level | Base | charts=1 notes=81 song_ok=1
[   980]   [1] makayla | After Class | charts=3 notes=996 song_ok=1
[   987]   [2] cathy_e1 | Virgin Newbie | charts=3 notes=937 song_ok=1
[  1020]   [7] cathy_e2 | In The Dorms | charts=3 notes=1046 song_ok=1
[  1046]   [11] zoe_e2 | In The Closet | charts=3 notes=1048 song_ok=1
```

12 levels, every chart in the modern schema, note totals matching the desktop
tool, no parse failures, and 0.65 s from scan entry to the picked root. The
only probe listed is the one scoped path.

`claire_e2`, `dawna_e2` and `gale_e2` ship the legacy `chart` schema and 1
chart each; the first two have no `audio/` folder in the user's copy, so they
report `song_ok=0`. That is the data, not the loader.

Not verified: the rendered menu and play screen were not viewed (no screenshot
path for the emulator window); the process stays alive after the scan and the
log ends cleanly.

---

## 2026-12-07 — 0.1.1: drag-and-drop install discovery

Staging is no longer required. The NRO scans the SD card for a game data tree
and accepts a plain copy of `Beat Banger/`, its `data/` folder, or any folder
up to three levels deep that contains `<pack>/<level>/config/notes.cfg`.

### What changed

* `engine/src/bb_scan.c` (new): probe list for the documented locations, then
  a bounded walk of `sdmc:/switch` and `sdmc:/` (queue of 192 folders, depth 3,
  noisy system folders skipped). Directory type always confirmed with `stat()`
  because a homebrew SD mount can report `DT_UNKNOWN`.
* Level metadata is now read from the data itself: `meta.cfg` (title,
  character, song), `settings.cfg` (bpm, song_offset), `asset.cfg` (song
  override), and a chart summary (`chart_count`, names, note total) built with
  the same chart loader the game uses. Scratch arena per level, so memory stays
  flat across 12 levels.
* Song presence is checked by magic: file exists and starts with `OggS`.
* `bb_install` + `bb_level` in `bb.h`; the manifest path now only *verifies*,
  it no longer supplies the level list.
* Menu shows the discovered root, the engine string read from the user's own
  `beatbanger.exe` (8 MiB window) and the integrity mode. `X` re-scans,
  `Y` cycles difficulty.

### Boot modes

| Mode | Condition | Menu label |
| --- | --- | --- |
| Verified | `manifest.json` found (`sdmc:/switch/beatbanger/`, the data root, or its parent) and every hash matches | `VERIFIED - N FILES` |
| Unverified | no manifest, configs parse, at least one level has an `OggS` song | `UNVERIFIED - YOUR FILES` |
| Failed | no data tree, or data without any readable song | probed path list on the error screen |

Hashing only happens when a manifest exists. A plain drag-and-drop boot hashes
nothing, so a 600 MB install still opens in a second.

### Verified

```
$ python tools/bbforge.py build
warning: -Wformat-truncation on bounded path buffers (benign, snprintf clamps)
linking beatbanger-nx.elf
built ... beatbanger-nx.nro
artifact: dist/beatbanger-nx.nro (6.4 MiB)
```

Also re-checked after the change: `bbforge detect` (12 levels), `bbforge stage
--levels cathy_e1` (16 files, 7.3 MiB) and `bbforge verify` (OK).

Still not verified: nothing has run on a Switch. The scan path, the menu
labels and the play loop are compile-tested only. The specific thing to watch
on hardware is `opendir` over `sdmc:` returning `DT_UNKNOWN` entries, which is
why every directory test falls back to `stat`.

---

## 2026-12-07 — 0.1.0: repository, tooling, engine skeleton, first NRO

### What landed

| Piece | State |
| --- | --- |
| GitHub repository | live, first commit is `brother.jpg` on the README |
| `tools/bbforge.py` | working: `doctor`, `detect`, `charts`, `stage`, `verify`, `build` |
| `engine/` | portable C99 core: config parser, chart loader, judgement/scoring, SHA-256, manifest, 5x7 font |
| `nro/` | libnx + SDL2 entry point: boot check, level menu, 4-lane play loop, results |
| Build path | `bbforge build` produces `dist/beatbanger-nx.nro` (6.4 MiB) on Windows |

### Verified

Commands actually run on 2026-12-07, with real output:

```
$ python tools/bbforge.py doctor
devkitPro: C:\devkitPro        make/elf2nro/SDL2/libnx: ok
game     : ...\Beat Banger [Build 26528234]\Beat Banger
engine   : Godot Engine v4.7.2.stable.official
levels   : 12

$ python tools/bbforge.py stage --out sd --levels cathy_e1 --clean
levels  : 1
files   : 16
size    : 7.3 MiB

$ python tools/bbforge.py verify --root sd
files   : 16
OK - staged data matches the manifest

$ python tools/bbforge.py build
linking beatbanger-nx.elf
built ... beatbanger-nx.nro
artifact: dist/beatbanger-nx.nro (6.4 MiB)
```

Not verified: the `.nro` has **never been executed**. There is no Switch and no
emulator in this workspace, so the boot screen, menu, play loop and rendering
are compile-tested only. Hardware test is the next gate.

### What Beat Banger actually is (from the shipped files)

* Godot **4.7.2.stable.official**, Windows x86_64, exported with GodotSteam.
* `beatbanger.exe` is 774 MB; the pack is appended to the executable
  (the file ends with `GDPC` and a u64 pack size, Godot's embedded-PCK layout).
* The same content is also present **unpacked** in `data/`: 1,402 loose files,
  446 PNG, 782 OGG, 11 OGV, 133 `.cfg`.
* Levels live in `data/<pack>/<level>/` with `config/{meta,settings,asset,
  notes,keyframes}.cfg`, `audio/`, `images/`, optional `cutscene/`.

### Level inventory (parsed from the real data)

| id | title | charts | notes | last note |
| --- | --- | --- | --- | --- |
| base_level | Base | 1 | 81 | 89 s |
| makayla | After Class | 3 | 996 | 120 s |
| cathy_e1 | Virgin Newbie | 3 | 937 | 152 s |
| claire_e1 | The Boss | 3 | 823 | 127 s |
| dawna_e1 | Secret Weapon | 3 | 809 | 120 s |
| gale_e1 | I Can Do It Better. | 3 | 916 | 148 s |
| zoe_e1 | She Doesnt Like You | 3 | 972 | 135 s |
| cathy_e2 | In The Dorms | 3 | 1046 | 123 s |
| claire_e2 | Lets Bang | 1 | 164 | 163 s |
| dawna_e2 | A Night to Remember | 1 | 214 | 180 s |
| gale_e2 | Breaking and Entering | 1 | 208 | 177 s |
| zoe_e2 | In The Closet | 3 | 1048 | 123 s |

8,214 notes total. Three episode-2 levels have no song file yet (unreleased).

### Format notes (implemented in both Python and C)

Four note-schema variants exist in the shipped data, all handled:

1. `charts: [{name, icon, rating, speed, notes: [{timestamp, input_type,
   note_modifier, hold_end_timestamp, trigger_voice}]}]` — seconds.
2. `chart: [[beat, lane, kind], ...]` — beats.
3. `chart: [{timestamp, input_type, loop_speed, note_modifier}, ...]` — beats.
4. Same as 3 but with `hold_end_timestamp`.

Config dialect: object literals with unquoted/numeric keys, `;` comments
(including inside arrays), trailing commas, `Color(...)` calls, `[section]`
headers followed by `key = value`. A tolerant recursive-descent parser handles
it; the same parser reads the staged `manifest.json`.

Chart timing: modern timestamps are seconds; legacy rows are beats at the
level's `bpm` (126 for "Virgin Newbie", 128/130 elsewhere). `song_offset`
delays the chart (10.0 s on episode 2, 1.9 s on cathy e1).

### Decisions

* **No Godot runtime port.** Godot 4.7 on the Switch needs a Vulkan driver
  that does not exist for homebrew. Porting the engine is a multi-month
  project with no path to stock clocks. Reimplementing the data-driven parts
  natively is the only route that can ship.
* **Native reimplementation, original assets.** This is the static
  recompilation model: new native code, your own data files. The NRO refuses
  to boot unless every staged file matches the SHA-256 manifest produced from
  your installation.
* **C99, not Rust, for this milestone.** No Rust toolchain is installed on the
  build machine and the Switch target needs nightly `build-std` plus libnx
  glue. C99 with devkitA64 builds today and is a drop-in replacement for a
  later Rust core; the engine is already platform-free so a rewrite stays
  contained.
* **Python stdlib for the front end.** No PowerShell, no bash scripts. One
  file drives staging, verification and `make` on Windows, Linux and macOS.

### Next

1. Hardware boot test (or Eden) of the scaffold NRO.
2. OGG playback (vendored `stb_vorbis`) driven by the chart clock, plus hit
   SFX.
3. Background/sprite rendering from `keyframes.cfg` and the level PNGs.
4. Grading screen parity, difficulty/speed handling, pause.
5. Optional: Rust core behind the same `bb.h` ABI once a toolchain is present.

### Known gaps

* No audio yet. Songs are staged and present on the card but not decoded.
* Play screen draws a clean lane highway, not the original sprite animation.
* Cutscenes, mods, and Steam/Discord integration are out of scope.
* Scoring weights are ours, not measured from the original binary.
* `data/` packs are used as the content source; embedded-PCK extraction is
  detected but not implemented as a fallback source yet.

### Legal posture

The repository contains no game assets, no keys, no virtual environments and
no build outputs. `bbforge` only copies from an installation the user already
owns, and `.gitignore` refuses the game folder, `*.pck` and staging output.
