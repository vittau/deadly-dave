# AGENTS.md

Reimplementation of *Dangerous Dave* in C99 + SDL3: one executable that reads
`res/` at runtime. No package manager, no test framework, no generated sources
except the icons.

## Build and run

- `make` builds `ddave` against the system SDL3 (`pkg-config sdl3`). Fast, use it
  while iterating. It compiles with `-std=c99 -Wall` and is warning-free; there
  is no linter, formatter or typecheck besides that. On macOS it also builds
  `Deadly Dave.app`; a bare binary is opened by Terminal when double-clicked.
  `make EXTRA_CFLAGS=-Werror` (and the same on `tests/Makefile`, which also
  takes `EXTRA_LDFLAGS`) is what the CI runs. The `make` build is the
  development build: it defines `DD_DEV_SHORTCUTS`, which turns on F10 and
  `-record` (see the Gotchas and Demos). CMake defines it only for a Debug
  build, so the releases have neither. `-rdynamic` is only passed on Linux,
  where `main.c`'s crash handler prints a backtrace.
  `-Wextra` only adds the unused parameters that the state, route and callback
  functions share a signature for (`dave_state_*`, the monster states,
  `game_popup_routine()`, the soundfx `stop`/`resume` callbacks); that is on
  purpose.
- The same sources also have to build with MSVC (the Windows CI job, Ninja plus
  `cl`), so anything POSIX only has to be guarded. See the Gotchas.
- CMake (`cmake -S . -B build -G Ninja && cmake --build build`) fetches and
  statically links SDL 3.4.16 and writes the binary to the repo root as
  `deadly-dave`. This is what CI and the releases use; configuring takes ~40s
  because it clones SDL.
- The game `chdir`s to `SDL_GetBasePath()` and reads `res/` from there. Run it
  from the repo root (or from `Deadly Dave.app`); from anywhere else it prints
  "Could not find the game assets" and exits `-6`.
- `make app` (macOS) builds the bundle. It copies the binary, so re-run it after
  a rebuild to test the bundle. `make icon` regenerates `assets/icon.*`.

## Tests

- `cd tests && make`. `./tests/test_display` checks `display_compute_geometry`
  (framebuffer width, scaling, centring) and is pure: run it after touching
  `display.c`, and update its expected widths if the geometry changes. It links
  `filter.c` and `ntsc.c` as well, because `display.c` does; `tests/Makefile`
  adds `-lm` for the NTSC filter's `sin`/`cos`/`pow`/`exp`.
- `./tests/test_filter` checks `filter_output_height`, the scanline pattern
  (`filter_render` at twice and three times the source height, where a row that
  straddles the dark half must come out blended) and the CGA composite model
  (double width, white left white, white and black stripes decoding to the
  published old CGA artifact palette's orange and blue, solid cyan sea green,
  solid magenta lavender, the title fire red, a pattern the same on every
  line). It is pure and links only
  `filter.c`, `composite.c` and `ntsc.c`.
- `test_display`, `test_filter`, `test_config`, `test_highscore`, `test_demo`,
  `test_pacer`, `test_trace` and `test_invfreq` (which writes `out.raw` into `tests/`,
  gitignored) run headless, and `.github/workflows/ci.yml` runs them on every
  push, on Linux and macOS, and once more on Linux under ASan and UBSan. They
  are leak free and sanitizer clean; keep them so. `test_monster` opens a
  window and needs a real display, so the CI only builds it.
- `./tests/test_demo` checks `demo.c`: the decoding of a frame, a gap and the
  end byte, the original's button counter, a recording played back frame for
  frame, and that every `res/demos/demoN.dav` reads to its last byte. It reads
  `../res/demos`, so run it from `tests/` like the others.
- `./tests/test_trace` checks `trace.c`, the line a step of a demo is
  written as (sorted monsters and shots, the flags in hex, a refusal instead
  of a line cut short), and that every line of `tests/demos/*.trace` comes
  back the same through it.
- The demos against the original: a development build's `-verify-demo <n>`
  plays demo n windowed, with no title, no clock and a frame shown every 256
  steps, and checks every step (level, Dave's x, y, flags and sprite, the
  score, the lives, the monsters in play and the shots in flight) against
  `tests/demos/demo<n>.trace`, what `UNPACKED_DAVE.EXE` does in the same demo;
  it prints the first step that differs, both ways, and exits 1. Demos 1 to 5
  are the original's own; 11 to 20 are random ones, one a level from 1 to 10
  (`tests/demos/demo<n>.dav`, written by `random_demo.py`, which the game does
  not ship), since the original's five never visit levels 1, 6, 7, 8 and 10.
  After a death the original waits for a key before the next life, which a
  demo never presses, so a trace that ends with a line saying so is matched
  up to there. The fifteen take about five seconds, and the CI runs them on
  Linux and macOS (`SDL_VIDEO_DRIVER=dummy SDL_AUDIO_DRIVER=dummy`) and fails
  if they take 15 seconds or more; keep it that fast. Run them after touching
  `dave.c`, `monster.c`, `plasma.c`, `bullet.c`, `tile_at()`, the pickups,
  the scoring or the order of `game_level()`.
- The traces are written by `scripts/trace-original/trace_demo.py <n>
  <out>`, which runs the original (from `original/`, gitignored) headless in a
  small 8086 interpreter (`emu.py`, `dos.py`; needs `pip install capstone`)
  and takes 10 to 50 seconds a demo. `--dav file.dav` plays any demo file in
  the original instead (a `-record`ing, or `random_demo.py <level> <seed>
  <steps>`), to check any level; a few seeds a level, run side by side, are a
  cheap way to look for a difference after a change. Do not hand-edit the
  traces.
- `./tests/test_pacer` checks `pacer.c`'s pure half (`pacer_budget_ns()`,
  `pacer_account()`): the FPS LIMIT budgets, that a second of frames at any
  rate runs the 71 steps a second holds, a short frame carrying its time, a
  stall capped at `LOGIC_MAX_STEPS` and the deadline. It links `display.c`
  and the filters, because `pacer.c` asks the display for its refresh.
- `test_monster` does not link `game.c` or `display.c`: it carries its own copies
  of the drawing, input and asset loading code. It exercises `tile.c`,
  `plasma.c` and `monster.c` for real, but a change in `game.c` will not show up
  there.
- The third argument of `invfreq_decode_soundfx()` is samples *per symbol*, not a
  buffer size; every tune has its own value in `soundfx.c` (the jumping sound is
  346). A too large value writes far past the buffer and the process dies with
  SIGBUS, which is what `test_invfreq` used to do.
- `./tests/test_config` checks the settings file parser: a full file, the lines
  it has to tolerate (comments, blank lines, CRLF, an unknown key, a key with
  spaces around it, a non numeric value, a last line with no newline), the range
  guard on `fps_limit`/`filter` and the `config_format()` → `config_parse()`
  round trip. It is pure and links `config.c` for the parser alone.
- `./tests/test_highscore` checks the high score table: the original's
  defaults, where a score lands (a tie goes below the older row, the last row
  falls out), the file's tolerated and rejected lines, the sort of a hand
  edited file and the `highscore_format()` → `highscore_parse()` round trip.
  It is pure; it links `config.c` only because `highscore.c` finds its file
  through `config_pref_path()`.

## Settings

The pause menu rows are kept between runs, except WARP and ASSISTS. ASSISTS
(`g_assist` in `game.c`: OFF, NO ENEMIES, INFINITE LIVES, GOD MODE) is kept out
of `config_t` on purpose, so every launch starts with it OFF; do not add it to
the file. Each assist is a mode of its own, not a stack, and every score gain
goes through `game_add_score()`, which divides it by the assist index plus one.
GOD MODE makes water, and the fire and vines on the bottom map row, solid for
Dave through `dave->solid_hazards`, set by `game_level()` before each tick and
read by `dave_type()` in `dave.c`: a Dave who cannot burn would otherwise
sink through the floor and loop back in at the top of the screen. Fire and
vines above the bottom row stay passable on purpose. NO ENEMIES leaves the monsters loaded and only skips their tick, drawing and
collisions, so turning it off brings them back where they were. Changing
ASSISTS restarts the run on level 1 and a WARP jump restarts it on the level
jumped to, both through `pause_menu_restart_run()` (score 0, `GAME_START_LIVES`),
so a score is never carried across an assist change or a jump.

`config.c` / `include/config.h` owns
them: `config_t` carries V-SYNC, FPS LIMIT, FILTERS, MODE, SCALING, VIDEO MODE,
SCROLLING, VOLUME and RUMBLE, and the keyboard keys, with the
defaults in the `g_config` initializer in `game.c` (a first run, or a deleted
file, gets vsync on, the frame paced to the display's refresh, no filter, full
screen, pixel perfect scaling, VGA, the original scrolling, full volume, rumble
on and WASD plus the arrows, Space or left Ctrl to fire and J for the jetpack).
VOLUME (OFF, 25, 50, 75, 100; the font has no `%`) is the audio stream's gain,
set by `soundfx_set_volume()` at startup and from the row. RUMBLE gates
`input_rumble()`: a heavy buzz the step Dave catches fire (the rising edge of
`dave->on_fire`, kept in `game->dave_was_on_fire`), a light one on the trophy,
and a short one when the row is turned on.

The keys have no menu: `config.ini`'s `key_left`, `key_right`, `key_up`,
`key_down`, `key_fire` and `key_jetpack` take up to `KEYS_PER_ACTION` (2) SDL
key names, comma separated (`key_fire=Space,Left Ctrl`), stored as scancodes.
`config_parse()` reads them with `SDL_GetScancodeFromName()`, which needs no
`SDL_Init()`, so the parser stays pure; a name SDL does not know is skipped on
its own, and a line with no name it knows leaves the action as it was, so a
typo cannot leave an action without a key. `input.c` reads them
(`key_action_held()`, `key_action_is()`). Escape, Enter, the function keys
and the pad are not remapped, and the pause menu's cursor also follows the
arrow keys (`menu_up`/`menu_down`), whatever up and down are bound to. `config_load()` runs right after `SDL_Init()`
in `game_main()`, before the window is created, so MODE decides that window, and
it runs before `display_init()`, which is handed SCALING and reads the filter
mode, so both are already in place when the texture is sized; FPS LIMIT is only
read by the pacer. Every pause menu change calls `config_save()`, as do
`toggle_fullscreen()` and `toggle_scale_mode()`, because `Cmd`/`Alt`+`Enter` and
`F5` go through those two as well. `-w` overrides MODE for that one run and is
deliberately not written back.

`FPS_LIMIT_REFRESH_INDEX`/`_UNLIMITED_`/`_COUNT` live in `config.h` rather than
`game.c`, because they are the range of a persisted field and `config_parse()`
has to guard it; the labels and the pacing stay in `game.c`.

The file is `<SDL_GetPrefPath("vittau", "deadly-dave")>/config.ini`, a plain
`key=value` list: `~/Library/Application Support/vittau/deadly-dave/` on macOS,
`%APPDATA%\vittau\deadly-dave\` on Windows, `~/.local/share/vittau/deadly-dave/`
on Linux. The two strings are the directory name SDL builds, so they follow
SDL's rules and match the bundle identifier. **Never** write next to
`SDL_GetBasePath()`: on macOS that is inside the `.app`, which is read-only once
installed and whose code signature writing to it would break. `config_parse()`
and `config_format()` are pure and tested; a key this version does not know, a
malformed line and a number out of range are skipped one at a time, so a
hand-edited file, or one written by a newer version, still loads what it can.
Keep a new setting by adding it to `config_t`, to both branches of
`config_parse()`, to `config_format()` and to the `g_config` initializer.

## High scores

`highscore.c` / `include/highscore.h` are the original's table, decoded from
`UNPACKED_DAVE.EXE`: five rows of score, name (up to three characters) and
level, the default being five `JON` rows of 100 points on level 1 (at
`0x25f53`, 9 bytes a row: the level, the five score digits, the name). A score
only takes a row it beats outright. The original checks it whenever a run ends
(`[0x5792]`, set when the lives run out and when the ending closes; the quit
path skips it), and so does `game_end_run()`:

- a new high score shows the table over the scene with `YOU GOT A HIGH SCORE!`
  in a bottom bar, the player names the row and the title screen follows,
  as in the original;
- a lost run without one shows `GAME OVER` in that bar, as the original, and
  then the table, which the original does not (its only other table is the
  attract loop after the demo, see Demos);
- a won run without one shows the table.

The scene behind is the ending for a won run (the table shows its level as
`WON`, level 11 in the file) and otherwise the level Dave died on, its tiles
still animating. The banner and the table wait 1000 steps, the original's 1000
frames, or a press after `RUN_END_SCREEN_GUARD`. A name is typed on the
keyboard (Backspace or Left erase, Enter keeps it); a pad steps through
`highscore_name_chars` with the D-pad, A takes the character shown, B erases,
and A with the name full or Start keeps it. The one shots behind this
(`pressed`, `typed`, `erase`, `pick_*`) are only read by those screens.

A score made under ASSISTS enters the table with a `*` after its level
(`assisted` in the row), the original's own `*` glyph. The file is
`highscores.ini` next to `config.ini` (`config_pref_path()`), one
`score,level,assisted,name` line a row with the name last so it can hold a
space; like the settings, a bad line is skipped on its own and a hand edited
file is sorted on load. It is written once a new row is named.

## Demos

The original's attract mode is decoded from `UNPACKED_DAVE.EXE` (the mode is
`DS:0xaa`: 3 the title, 1 a demo, 2 the high score table, 0 a game). Its
title waits 200 loops of 6 frames for a key; then it plays one of its five
demos at random, shows the table for 1000 frames and goes back to the title,
and a key in any of them starts a game. The port does the same:
`start_intro()` returns `INTRO_DEMO` after `INTRO_ATTRACT_STEPS` (1200) steps,
`gameloop()` plays the demo through the ordinary state machine with
`g_demo_active` set, the demo's end goes to `G_STATE_HIGHSCORE_TABLE` through
`game_end_run()` (which never inserts a score for a demo), and any press
returns `GAMELOOP_START_GAME`. A demo plays with ASSISTS off (restored after),
has no pause menu, and skips the blinking start.

- `scripts/extract-demos.py` writes `res/demos/demo1.dav`..`demo5.dav` from
  the table at image `0xb310` (`DS:0x57a4`), byte for byte; the format is in
  its docstring and in `demo.c`. Regenerate them, do not hand-edit them.
- A demo frame is read only on a step `game_level()` ticks Dave, after the
  scroll check, as the original reads one per pass of its main loop.
- The original's buttons act on release, or every 30 frames held, through a
  counter that rests at 30 (`DS:0xac`/`0xad`, code at `0x4948`), and only for
  a living Dave: that is `demo_button()`. Live play goes through it too, with
  the counters in `game->fire_button_timer`/`jetpack_button_timer`, fed by
  the held fire and `jetpack_held` (the pad's `B` included), so the player's
  fire and jetpack behave as the original's and a recording replays exactly.
  Do not go back to firing on the press: `keys_state.fire` and `.jetpack` are
  overwritten by `game_level()` with the counters' one shots.
- All five demos are in `g_attract_demos[]` and play out frame for frame as
  in the original, because Dave, the monsters, the shots and who hits whom
  follow the original's own code (see "Dave's movement" and "Monsters and
  shots"). That was checked by running `UNPACKED_DAVE.EXE` in an 8086
  emulator and comparing Dave's position and state, every monster and every
  shot, step by step, against this port playing the same demo. A change to
  any of them that breaks a demo is a change away from the original.
- A development build records a demo with `-record <n>` (and `-l`): the game
  starts on the level with no title, every step's held input is written in the
  original's format, and since the buttons act through `demo_button()` in
  every game, a recording replays exactly on this port. It is written to
  `res/demos/demo<n>.dav` when the game ends. Record with the keyboard: the
  format has a single up, so the pad's climb-only up would replay as a jump.

## Dave's movement

`dave.c` is the original's Dave routine (`0x1b16`) carried over branch for
branch, with its state flags in `dave->flags` (`DS:0x6156`: `DAVE_FL_JETPACK`,
`_CLIMB`, `_GROUND`, `_FALL`, `_JUMP`, `_ALIVE`, `_DYING`); `dave->state`,
`face_direction` and the sprite fields are derived from them after every step
for the drawing. Do not "fix" its quirks, they are what makes a demo replay:

- The direction is a latch (`dave->dir`, `DS:0x57e2`): every step with a
  direction held sets it, and Dave consumes it when he acts. He acts on the
  ground every third step, jumping or on a tree every second, falling or
  flying every step (`act_count`, `DS:0x5794`). So up held jumps again on
  landing, up pressed in the air is kept for the landing, and a side latched
  while falling keeps him drifting until something blocks it.
- Every collision is the original's probe points on the original's tile
  types (`dave_type()`: brick, deadly, empty; `dave_climbable()` for trees),
  found by `tile_at()`. The jump is its table (`dave_jump_dy[]`, `DS:0xba`),
  walking is 2 pixels a step, falling 1, flying 1, a ledge drops him 1 pixel
  down and 1 sideways, and y wraps at 256 (he falls out of the bottom and back
  in at the top). Fire and water kill him in his own act (`DAVE_FL_DYING`),
  he blows up on the next step, and the life ends `DAVE_DEATH_STEPS` (300)
  steps after the explosion.
- `dave->scroll` is the original's screen, in columns (`dave_check_scroll()`,
  `0x44b0`): it moves 15 columns once Dave is past x 280 on it, or under x 32,
  right after each sideways step. The port draws its own camera, but the
  monsters, the shots and `tile_at()` go by this one, so the game plays the
  same on any window. Levels 4, 7 and 9 and every warp zone start him falling
  (`g_level_start_falls[]`, `DS:0x118`), a warp zone on the column in
  `g_warp_start_scroll[]` (`DS:0x192`). On a 320 pixel picture (a 16:10
  screen, the Steam Deck's) the ORIGINAL camera slides on the same step and
  at the same thresholds as this screen, a column a step.
- `dave->sprite` is the original's own sprite variable (`DS:0x573e`, a VGA
  tile number), set in the branches where it sets it and kept otherwise, so a
  fall keeps the pose of the jump or the step it came from, a landing faces
  the way he last went, and walking, climbing and the jetpack step through
  their four frames (`DS:0x466`, `0x436`, `0x406`, `0x3a6`, `0x3d6`) on the
  original's counters. The traces carry it, so a demo checks it every step.
- The pad's climb-only up (`climb_up` without `jump`) sets `dir_no_jump`:
  that latch climbs and flies but never starts a jump.

## Pickups, score and lives

`game_do_pickups()` is the original's 0x3dd5: a living Dave between y 17 and
165 takes what is in the cell his top left corner is in, the one to its right,
the one below and the one diagonally below (`tile_at()`), in the order of the
original's item table (`DS:0x23a`): the door, the jetpack, the gun, the trophy,
the treasures. So he takes a treasure a cell ahead of him, as the original
does. The points are the original's (`DS:0x24e`, the tiles' `score_value`):
teal gem 100, purple 50, red 150, crown 300, ring 200, scepter 500, trophy
1000, gun and jetpack nothing, and the door, which only opens with the trophy,
`DOOR_SCORE` (2000). `game_add_score()` gives a life back every 20000 points
(`EXTRA_LIFE_SCORE`) while Dave has fewer than `GAME_START_LIVES`, and stops
the score at 99999 (`SCORE_MAX`), as the original's 0xa34. The gun, the
jetpack and the trophy go with every level load, a warp zone's included,
because the level loader makes a new Dave, as the original clears them
(0x4f83).

A life lost (`DAVE_DEATH_STEPS` after the explosion) restarts Dave at the
level's start with the original's screen at column 0, every shot and
explosion gone (`game_clear_shots()`), and `game_level_blinking()` blinks him,
hidden `BLINK_HALF` (10) steps and shown as many, until a game key was pressed
in the cycle, checked only at its end, as the original's 0x3235 does (it reads
the BIOS keyboard buffer, so a key tapped earlier in the cycle counts). A
demo skips that wait; the original, which reads the real keyboard there, would
wait for ever.

## Monsters and shots

The monsters are the original's monster routine (`0x2b87`): a monster moves
one entry of its level's path every `MONSTER_MOVE_STEPS` (5) steps, its four
frames step on every second move (`monster->frame`, drawn a move late, as the
original draws the frame before it moves it on, and starting at random from 0
to 2 while the first drawing is frame 0, 0x4e73), and it starts where the original's monster table
puts it (`0x25b66`, `DS:0x5742` at run time: enabled, x, y, path offset,
calmness, four of each). The `.ddt` files do not carry that, so
`game_assign_monster_calmness()` hands each monster the entry nearest its x,
from the level's own row or, for a warp zone, the row of the level whose chunk
it shares, together with the level's monster size (`g_monster_width[]` and
`g_monster_height[]`, `DS:0x146` and `0x156`).

On the steps it moves, if it is on the original's screen (`0 <= x - view_x <
340`, `view_x` being `dave->scroll` in pixels) and its plasma is gone, its
countdown drops by one, and once it is under one, and only while Dave is
alive, it fires and the count restarts from its calmness: from 16 pixels left
of it, or from its right edge, halfway down its height, unless that point is
in a brick. A shot (`0x2e1b`) moves 2 pixels a step and is gone when a brick
is 2 pixels ahead of its left edge or 16 past it; Dave's bullet also when it
leaves the original's screen. `game_level()` runs a step in the original's
order: the fire button (`game_fire_bullet()`, before Dave moves), Dave, the
monsters, the shots, then `game_do_collisions()` (`0x35ed`): a monster within
`width` of Dave's left and 13 of his right, `height` above him and 16 below,
blows both up; the bullet hits a monster within 5 of its left, `width` to its
right, 2 above and `height` below, for 100 points times the level; a plasma
hits Dave within 15 of his left, 12 of his right, 2 above and 15 below.

An explosion (`0x16f6`) shows tiles 129 to 132 in turn, a frame every 13
steps, for 110 steps, and on each new frame sinks 2 pixels unless a brick is
under it or it is down at y 152 (`tile_explosion_sink()`). Dave's sinks on
its own (`dave->explosion_y`): he stays where he died, as the traces show.

## Sounds

The tunes are the original's own sound table (image `0x1c2e0`, 16 bytes a
sound: the offset of its words, its priority and its rate), checked word for
word; `tune_sources[]` in `soundfx.c` names the original's number of each.
A word lasts `65536 / rate` PIT ticks, which is the samples per symbol there
(242 at rate 10). The original's rule is kept: a tune only cuts short one of a
lower or equal priority (falling 11, explosion and the jetpack 20, the trophy
15, the treasures, the door and the item sound 10, the rest 0), and the
priority drops to 0 when a tune ends. `halt` is the original's `0x749b`, which
ends any tune: on landing, before a death in the air, before an item's sound
and into a warp; `stop` and `resume` only pause it for the pause menu. Dave
bumps into a wall on the ground (sound 1), an extra life plays the item
sound, the warp drop plays the falling sound after its first pause, and the
corridor clicks a step every fifth move, as the original.

## CRT filters

`docs/CRT.md` explains the theory and the port in full. In short:

- `ntsc.c` / `include/ntsc.h` is a scalar C99 port of Shay Green's `snes_ntsc`
  0.2.2, stripped of the SIMD, hi-res and field-merge paths. It takes RGB555
  palette indices and writes RGBA8888. The palette table is 32768 entries × 128
  words (~16 MB) and is built once by `ntsc_create()`; that is a visible pause,
  so the game builds it lazily the first time NTSC is enabled and only frees it
  in `filter_quit()`.
  It uses the library's full 8-bit internal range (`NTSC_RGB_BITS 8`). Do not
  switch back to half range (`rgb_bits 7`): it leaves headroom for doubled
  hi-res pixels and needs a brightness boost elsewhere to compensate, so with no
  shader to do that it just renders the game at half brightness (midtones
  crushed, only saturated colours reaching full scale).
- `filter.c` / `include/filter.h` owns the `FILTERS` mode
  (OFF/SCANLINES/NTSC/BOTH), quantises the framebuffer to RGB555, runs the
  blitter (or the CGA composite model), and applies the scanlines (luminance-weighted `>> 1`, alpha preserved,
  except the weight saturates at `SCANLINE_MAX_LUM` so white keeps a faint trace
  instead of escaping the effect entirely).
  The bands are **half a game row** tall, as if 320x200 were
  shown on a 640x400 screen, so the scanlines need more rows than the source:
  `filter_output_height(src, dst)` returns `2*src` when `dst` is a multiple of
  it, `dst` itself otherwise (a row per physical row, no row dropped or doubled
  by the scaler), and `src` when the picture is too short for half rows. A row
  that straddles the edge of the dark half is mixed between dimmed and original.
  `display.c` must therefore size the texture with **both** `filter_output_width`
  and `filter_output_height`, and rebuild it when either changes; `filter_render`
  takes `src_height` and `out_height`.
  NTSC widens the image: `filter_output_width(w)` is `((w-1)/3 + 1) * 7`, so a
  320 pixel framebuffer becomes 749.
- `composite.c` / `include/composite.h` takes NTSC's place while VIDEO MODE is
  CGA (`filter_set_cga()`, called by `game.c` at startup and from the VIDEO
  MODE row): the CGA's own composite output, since the Blargg filter is an
  SNES encoder and cannot make the CGA's artifact colours (see `docs/CRT.md`
  section 5). It is a port of reenigne's algorithm as 86Box carries it
  (`src/video/vid_cga_comp.c`, GPL 2 or later, credited in the file), whose
  `g_chroma_multiplexer[]` and `g_intensity[]` are his oscilloscope
  measurements of a real card: the original IBM CGA (the "old" revision), BIOS
  mode 4 with the colour burst on (what `UNPACKED_DAVE.EXE` sets, `mov ax,4;
  int 10h` at `0x6d91`; it never sets mode 6 or touches the palette, so the
  palette is the BIOS default bright cyan/magenta/white), a black border and
  the emulators' default knobs. Vitor asked for the most realistic output, so
  **nothing in it is tuned by eye**: do not bring back hue trims, a pixel
  phase, saturation or edge damping. It builds the signal one hdot (14.318 MHz
  dot, two per 320 pixel, four per colour cycle) at a time from each hdot's
  colour, the next hdot's colour and its phase, and decodes it the way a plain
  television does; each hdot is one output pixel, so `filter_output_width()`
  is `2*w`. Column 0 of the framebuffer is phase 0, as the first active column
  is on the card; the framebuffer width is a multiple of 8, so every centring
  offset is a multiple of 4 pixels (two colour cycles) and the original
  screen keeps the card's phase on any window. The port reproduces the
  published 16 colour old CGA artifact palette (checked with 640-mode
  patterns). On the game: solid cyan is a sea green (the water and the
  trees), solid magenta a lavender (Dave's face), white on black fringes and
  the title's magenta and black fire is red. A capture of Ultima II Vitor
  gave did not match it at any tint (it needs a 90 degree turn and still
  misses the fringes), so it comes from some other emulation; an earlier
  version was fitted to it and to photos, which this replaced. The per frame
  work is table lookups and a few integer sums per hdot.
- All three are `-lm` users (`sin`/`cos`/`pow`/`exp`/`sqrt`), hence the
  extra link line in the Makefile, CMakeLists.txt and tests/Makefile.
- The pause menu's `FILTERS` row cycles the mode. Like V-SYNC/FPS/MODE it is
  kept between runs (see Settings); the saved mode is applied before
  `display_init()`, so the texture is built at the filtered size from the start.

## Levels and the original game data

`original/` is gitignored and holds the original game: `Dave.EXE` (LZEXE v0.91),
`UNPACKED_DAVE.EXE` (it runs as is in DOSBox) and `EGADAVE.DAV`. Everything below
is decoded from `UNPACKED_DAVE.EXE`; the format is on the ModdingWiki
(`https://moddingwiki.shikadi.net/wiki/Dangerous_Dave_Level_format`).

- Levels start at `0x26e0a`: ten 1280-byte chunks of 256 path bytes + 1000 tile
  bytes (100x10, row major, one byte per tile = the `res/tiles/tileN.bmp` index)
  + 24 unused. Start state: motion flags at `0x257e8`, startX at `0x257f2` and
  startY at `0x25806` (both `u16[10]`). Monster table at `0x25b66` (80 bytes a
  level: enabled/x/y/offset/calmness, four of each). Warp map at `0x2583a`
  (level -> chunk); the warp view starts at the column in `0x25862` and Dave at
  `0x25862+20` (x, relative to that column); the warp startY is 16.
- A chunk can hold two levels: the main one on the left (where Dave starts) and
  a warp/bonus on the right. level1+level10 warp (chunk1), level2+level5 warp
  (chunk2), level6+level8 warp (chunk6), level7+level9 warp (chunk7). Those
  warps are the `levelN_secret.ddt` files, loaded when Dave walks off the level
  (`game_level_has_secret()`), as the original's 0x32cb has it: off the left
  along the hidden top row (y under 16, screen 0, x under 2), or off the right
  of the last screen (screen 80, x past 306), which only level 9 leaves open;
  anywhere else, and once the warp zone was visited, he is held at the edge.
  The rest of a chunk is plain level. A secret file is the same full
  100-column chunk with `D` on the warp start column, so the two definitions
  of a chunk are duplicates on purpose. A warp zone's door goes through the
  corridor with no intermission banner and back to the start of the level the
  warp was entered from (0x3b95), where it does not open again
  (`SECRET_LEVEL_VISITED`); that level's own door goes on as usual. The warp
  drop stands Dave at the top 30 steps, drops him a pixel a step to y 180 and
  waits 30 more, between two walls of the level's tile from `DS:0x17e`.
- A `.ddt` is the chunk transposed: one line per column, a comma separated tag
  per row, `;` at the end. A line carries 11 tags and the first is the row that
  hides behind the top HUD bar, so tag `T` in line `L` is column `L`, row `T-1`.
  Tags are 3 chars and go through `tile_create()`; `D` spawns Dave at
  `startX/16, startY/16`. A monster tag replaces the tile under it, so put it on
  a cell the original leaves empty.
- Tag to tile byte is not one to one. `TR1`/`TR2` (34/35) are the same drawing,
  but the tree corners are not: byte 43 is top-left (`TR4`), 44 top-right
  (`TR3`), 45 bottom-left (`TR6`), 46 bottom-right (`TR5`), because
  `tile_create_tree()` maps `TR5` to 46 and `TR6` to 45. `PPK`/`PPF` (30/31) look
  identical too, PPF being the one Dave falls through. Fire `FR1..4`, water
  `WT1..5` and vines `VI1..4` are animation phases of a single tile, and moss
  `  M`/`D+M` both draw the moss tile (`D+M` also spawns Dave).
- Decode a level to the full 100-column chunk, never cut it short: the game
  follows the window aspect ratio, so a wide window draws the whole level,
  including a warp half that cannot be reached from the main level. Cutting one
  only leaves the extra columns black.
- To check a decode, render every `ddt` cell back to its tile byte and compare it
  with the chunk bytes (must match everywhere). An independent cross-check is the
  vgmaps map, `https://vgmaps.de/files/pc/maps/dangerous-dave-in-the-deserted-pirates-hideout-level-NN-pc-map.webp`
  (`NN` 01..10; needs a browser User-Agent), which confirms the tile layer but
  draws the monsters by hand and is 150px tall, so it cuts the bottom row.
- The font is 8x6 glyph tiles: `res/font/<name>.bmp` is `res/tiles/tile(500+index).bmp`
  (white glyph on transparent) and `res/font/black/<name>.bmp` is
  `tile(600+index).bmp` (black glyph on white), `index` being the glyph's place
  in `font_chars[]` (`A-Z`, `0-9`, space, `, . ( ) ! ? - ' : *`).
  `scripts/extract-font.py` writes all of them from the original's own font,
  one per video mode in `UNPACKED_DAVE.EXE` (VGA at `0x20fc0` on the game's
  palette at `0x26b0a`, EGA as four planes from `0x1eb40`, CGA at `0x1d880`;
  128 ASCII cells of 8x8, the glyph in rows 1 to 6), into `res/tiles`,
  `res/font`, `res/ega-tiles` and `res/cga-tiles`; do not hand-edit them. The
  original stores the glyph dark on a white cell and draws white text by XORing
  the cell, so the black tiles are the cell as is (opaque, white background)
  and the white ones the XORed cell with its black left transparent; in VGA
  that XOR turns the glyph's grey anti-aliasing into orange and yellow pixels,
  as it does in the original. A new glyph goes at the **end** of both
  `font_chars[]` and the script's `FONT` list, then the script is rerun: the
  place in that string is the offset from tile 500, so inserting one in the
  middle would hand every glyph after it its neighbour's tile.

## EGA and CGA artwork

`res/ega-tiles` and `res/cga-tiles` hold the original's EGA and CGA tiles,
written by `scripts/extract-tiles.py` from `original/`, and the VIDEO MODE row
(VGA/EGA/CGA, kept in `config.ini`) picks between them and `res/tiles`. Every
set is loaded at startup (`g_asset_sets[]` in `game.c`) and the row only
repoints `g_assets`; a tile an EGA or CGA folder does not have (the popup box,
the port's additions above 157) is loaded from `res/tiles` into that set too.
The font is in every folder, from the original's font for that mode (see
`scripts/extract-font.py` under Levels and the original game data).

- Every tile is saved under the number of its VGA twin with the VGA file's BMP
  header, so the size, the bit depth and the alpha match and nothing in the
  game has to know which set it draws. Regenerate the folders with the script,
  do not hand-edit them.
- Both sources are a u32 count, u32 offsets, then the tiles: 0-52 are 16x16 with
  no header, the rest start with u16 width-1 and height-1.
  - EGA is `EGADAVE.DAV`. Pixels are 16 colour EGA, each row holding its four
    planes in turn (intensity, red, green, blue), each padded to a byte.
  - CGA is inside `UNPACKED_DAVE.EXE` at `0xc620`, RLE packed like the VGA set
    at `0x120f0`: a u32 unpacked length, then a byte with the top bit set copies
    `(b & 0x7f) + 1` bytes and any other repeats the next byte `b + 3` times.
    Pixels are 2 bits, four to a byte, on the bright cyan/magenta/white palette;
    some sprites carry junk bytes after their last row, which are skipped.
- The sprites are pre-shifted so the original could draw them on a byte
  boundary: four copies in EGA (401 tiles), two in CGA (239), against VGA's
  158. Only the unshifted copy is used: VGA 53-132 is `53 + shifts*(n-53)`, and
  the jetpack bar unit, 142, is shifted too. A few sprites end in a solid single
  colour row, the edge of the sheet they were grabbed from, which the script
  drops; it never does that to a level tile, where a plain last row is real
  drawing (two of the EGA water frames).
- The EGA and CGA sprites are sized a little differently, so each animation is
  placed with one shared offset where it best covers its VGA twin and cut or
  padded to the VGA size; the script prints every tile it moved. The 16x16
  level tiles stay put, except the pickups drawn on black (`PICKUPS` in the
  script: the jetpack, the trophy, the gun, the gems, the crown, the ring, the
  scepter), which move inside their cell the same way. No drawn pixel is ever
  cut: drawing that runs past the right or bottom edge grows the tile instead
  (the EGA jetpack frame, 141, and the CGA explosion's first frame, 129, are a
  row taller than VGA). Dave's alpha comes from the set's own mask tiles, the
  same way the VGA alpha matches the VGA masks.

## Gotchas

- SDL3, not SDL2: `SDL_Init` returns true on success, event types are
  `SDL_EVENT_*`, and the `SDL_Free*` names are now `SDL_DestroySurface` /
  `SDL_DestroyTexture`.
- Never `SDL_free()` the pointer from `SDL_GetBasePath()`. SDL caches it and
  frees it on `SDL_Quit`, so freeing it is a double free at exit (this really
  crashed before).
- Tiles are BMPs converted to RGBA8888; a pixel is transparent when
  `(pixel & 0x000000FF) == 0` (the alpha byte), not by a colour key. See
  `render_tile_idx`. Many tiles ship as 24 bit BMPs with no alpha at all, so the
  entity sprites are keyed out at load (`key_out_black_background`), which clears
  only the black reachable from the tile border and leaves enclosed black alone.
  Do not apply that to level or HUD tiles: they are meant to be opaque.
- The framebuffer is always 200px tall but its width follows the screen aspect.
  Do not hardcode 320. Use `display_width()`, `display_columns()`,
  `display_center_offset()` / `display_right_offset()`. `display_sync()` runs
  once per frame before `display_lock()`. A level narrower than the viewport is
  centred by `game_view_x()` with black on the sides, and projectile range is
  kept at the original 320px on purpose, so a wider window changes nothing but
  what you can see.
- SCROLLING has two cameras, both behind `game_view_x()`. ORIGINAL is the
  original's: `game_adjust_scroll_to_dave()` notices Dave near an edge and
  slides `scroll_offset` 15 columns, one a step, while `game_level()` draws
  without ticking anything, so the game stands still during the slide. SMOOTH
  keeps `view_px`, in pixels: `game_follow_dave()` runs right after Dave's tick
  (never before, or he lags the view by a step) and moves it just enough to
  keep him within `SMOOTH_DEAD_ZONE` of the middle, clamped to the level, so
  the game never pauses. It moves at most `SMOOTH_CATCH_UP` (4, above Dave's
  2) a step, except `game_set_scroll_to_dave()`'s snap on a level start or
  respawn. Switching the row hands each camera the view the other left, and
  the warp corridor zeroes both. No game logic reads either: monsters, plasma
  and the bullet go by level positions only. In CGA the SMOOTH view is
  rounded to an even pixel, since a composite pattern's colours depend on its
  column's parity and a one pixel scroll would flip every dither's colour.
- `display_compute_geometry()` pushes the picture down by half the difference
  between the two HUD bars, so the scene between them is what looks centered, but
  only as far as the window allows: a screen the picture exactly fills (1280x800
  on a Steam Deck) gets no nudge, otherwise the bottom rows, and the trophy
  banner on them, end up off the screen. `tests/test_display.c` checks both the
  "never past the bottom edge" and the "scene centered while there is room"
  invariants.
- SCALING has five modes (`DISPLAY_SCALE_*`, `DISPLAY_SCALE_COUNT`): PIXEL
  PERFECT, FIT, 1X, 2X and 3X. The fixed ones are the pixel perfect path with
  the factor capped at `mode - DISPLAY_SCALE_1X + 1`, so the window width
  becomes framebuffer up to `DISPLAY_MAX_WIDTH` and the picture stays 200/400/600
  pixels tall with black around it; a window too small for the factor gets the
  largest one that fits, and one under 320x200 falls back to FIT. Keep the fixed
  modes contiguous and in order. `F5` and the pause menu cycle all five, and
  `config_parse()` guards the range with `DISPLAY_SCALE_COUNT`.
- The game draws into an offscreen `RGBA8888` buffer that `display_lock()`
  hands out, not straight into the texture. `display_present()` locks the
  texture itself and runs `filter_render()` while copying, which is what lets
  the `FILTERS` mode change the texture width and height mid-run. `display_unlock()` is a
  no-op; do not move drawing back onto the texture or the filter loses its
  source. The filter is a frame operation, applied once per presented frame,
  so it goes on the `display_present()` side of the two clocks, never inside
  the state machine.
- Monsters, plasma and the bullet are drawn blended: `render_tile_idx` XORs
  their colours over what is behind them. The XOR must keep the sprite's alpha
  byte, or it produces alpha 0 pixels that render black and eat the level
  wherever the sprite touches a tile.
- The keyboard and the pad are read by `input.c` (`input_poll()`), which owns
  the one `SDL_Gamepad`. It does not touch the window: Cmd/Alt+Enter and F5
  come back as the one shots `toggle_fullscreen`/`toggle_scale`, which
  `get_keys()` in `game.c` acts on. The window losing the focus (or being
  minimised) raises `focus_lost`, and a level or the warp corridor then opens
  the pause menu through `game_wants_pause()`, as Escape does.
- Up held jumps again on every landing and up pressed in the air is kept
  for the landing, as in the original (see "Dave's movement"); do not bring
  back an edge triggered jump, a demo would no longer replay.
- Up is split on purpose. The keyboard "up" both jumps and climbs (faithful to
  the original); a pad's up feeds `keys_state.climb_up`, which only climbs and
  flies, and only the pad's `A` jumps. Keep the two apart.
- Pad input is split between `gamepad_update()` (held buttons and axes, once per
  frame) and `gamepad_event()` (the one shot buttons), both in `input.c`. The intro starts on
  Enter/Space or any face button, and `Start` there raises `enter` as well as
  `escape` on purpose: on the title screen it means "go", in game it is the quit
  popup. That popup is answered with the pad's `A` (yes, `key_y`) and `B` (no,
  `key_n`); `X` shoots and `B` also toggles the jetpack, so do not reuse those
  buttons without checking what reads the flag. `keys_state.key_y`, `.key_n`,
  `.enter` and `.quit` are only read by the popups, the intro, the ending and
  the end of run screens. The pad's `A`, `B` and D-pad also raise the high
  score name's one shots (`pick_accept`, `erase`, `pick_up`/`pick_down`),
  which nothing else reads.
- `game_shutdown()` is the only exit path. Route new exits through it so the
  process really terminates instead of leaving a window-less process behind.
- Portability, since the Windows CI job is MSVC: `access()`/`chdir()` are POSIX,
  and `game.c` reaches them through `dd_access`/`dd_chdir` (`<io.h>`/`<direct.h>`
  plus the underscore names on Windows). Nothing else may include `unistd.h`.
- The Windows icon is compiled by `rc.exe` from a generated `.rc`, and it reads
  `\a` inside a string as an escape: the path CMake writes there needs its
  backslashes doubled, otherwise the build fails with `RC2135: file not found`
  on the `D:\a\...` runner workspace. See `CMakeLists.txt`.
- `SDL_MAIN_HANDLED` belongs only in `game.c`, the one file that includes
  `SDL3/SDL_main.h`; SDL3 does not pull that header in through `SDL.h`, so the
  define is inert anywhere else.
- SDL picks the renderer backend (`SDL_CreateRenderer(window, NULL)`), which puts
  the frame scaling on the GPU and keeps the software renderer as a fallback. Do
  not pin it back to `SDL_SOFTWARE_RENDERER`. The framebuffer is a streaming
  RGBA8888 texture: lock it once per frame and write rows with `g_pixels_pitch`
  as the stride, never with `display_width()`. `display_init()` turns vsync on
  (`SDL_SetRenderVSync`); a backend that refuses it only prints a line, the loop
  paces itself anyway.
- The logic and the frames are two different clocks, and mixing them up is the
  easiest way to change the game speed by accident. The pacer is `pacer.c`;
  its accounting (`pacer_account()`) and budgets (`pacer_budget_ns()`) are
  pure and tested, only `pacer_begin_frame()` sleeps and reads the clock.
  Both loops (`start_intro()`
  and `gameloop()`) ask `pacer_begin_frame()` how many 14 ms steps have come
  due and run the state machine that many times, while `display_sync()`,
  `display_lock()` / `display_unlock()` and `display_present()` stay one set per
  frame. So a state function draws twice in a frame that owed two steps, and
  work that belongs to the frame rather than to the tick does not go inside one.
  The 14 ms step is the game speed (every movement, animation, timer and monster
  tick is one step), so it is not a knob: changing it changes the whole game.
  Keep the single `get_keys()` per step too, and do not hoist it out to once per
  frame - the one shot flags (`jetpack`, `key_y`, `key_n`) are rebuilt by every
  call and the presses behind them come out of the event queue, so one J reaches
  exactly one step; polled once for two steps, one press would toggle twice.
- The frame budget comes from the display, not from a constant:
  `display_frame_period_ns()` reads the refresh rate of the screen the window is
  on, every frame, because the window can be dragged to another one. It aims a
  1/64 margin *under* one refresh on purpose. Aim over and the loop drifts past
  each blank a little more every frame until it drops one, a hitch every few
  seconds; aim under and it never sleeps at all and vsync alone decides when the
  frame goes out. A rate of 0 (some backends and virtual displays) or anything
  outside 24-360 Hz falls back to 60 Hz. A frame that owes no step is dropped
  whole, which is why `display_sync()` runs *after* the step count and not
  before: above ~71 fps the game presents only when the logic actually moved.
  `LOGIC_MAX_STEPS` caps the catch-up, so a dragged window or a suspend skips
  the time it missed instead of replaying it.
- `render_tile_idx` is the hot path (the visible level is ~1000 tiles of 64
  pixels each frame): it resolves the source and destination rows once per line,
  skips whole rows out of view and reads `surface->pitch`. Keep any change to
  that loop row based, and leave per-pixel work out of it.
- Which sprites are XOR blended is the `blended_sprites[]` list in `game.c`,
  turned into `g_blended[]` while the assets load. Add new blended sprites there
  or they will be painted opaque.
- The state structs and their tiles are allocated with `calloc()`: the drawing
  and collision code assumes every field starts at zero. Keep it that way
  instead of trusting `malloc`.
- The warp corridor between levels is authored for the original 320 pixel
  screen, so the warp state lays the view out against that width: it sets
  `view_columns` (which `game_view_x()` uses instead of the level's own
  `level_columns`) to 20 and paints the framebuffer outside the centred 320 pixel
  picture black. The walk itself ends at x 304 (`WARP_WALK_END`, the
  original's) in level coordinates, not at the viewport edge. Both used to follow the viewport, which
  made the corridor show its undrawn length and the intermission last as long as
  the corridor on a wide window.
- `get_keys()` never clears `keys_state.quit` once it is set. `enter` is
  rebuilt by every call, raised only by a fresh Return or a pad button event,
  so it is one shot; the pause menu still keeps its own edge
  (`pause_prev_confirm`), since a pad's `A` and Start both raise it.
- F10 is a development shortcut that jumps to the ending screen from any game
  state, so the last screen can be looked at without playing the ten levels. It
  is a one shot flag on `keys_state_t.congrats`, set by `get_keys()` and read at
  the top of `game_state_step()`; the ending then ends the run as it does after
  the last level, so the score goes through the high score table (see High
  scores) before the title screen. Not F11: macOS takes that key for
  "Show Desktop", so it never reaches the window. It only exists in a build
  with `DD_DEV_SHORTCUTS` (`make`, or a CMake Debug build), so a release never
  ends a run, or writes a high score, on a stray F10.
- The intro is authored as a 320 pixel wide picture: `draw_tile_centered()` puts
  the tiles in the middle of the framebuffer (the maze is 80..240 wide on a 320
  pixel one) and the three text lines go through `draw_text_line_centered()`,
  which assumes 8 pixel wide font tiles. Add text through that helper rather
  than hand tuning an x offset; the title screen has no F1 help screen, that line
  was removed. `draw_char()` finds a glyph by looking it up in `font_chars[]` (A-Z,
  0-9, then `space , . ( ) ! ? - ' : *`) and adds the offset to the 500 or 600 tile
  block, so that order has to keep matching the font tiles in `res/font`.
- The ending screen is a box of 16 pixel grail tiles sized around its text and
  centered on the framebuffer, with black around it, not a frame spanning the
  window: the widest line and the block of lines, each with 4 pixels of air,
  rounded up to whole tiles and framed by one more on every side. For the text the
  original ships that comes to 20x10 tiles, 320x160, which is why it lands exactly
  on the width of the original screen and keeps that size on a wider one. The
  lines are therefore centered against the box by hand, not with
  `draw_text_line_centered()`. `draw_grail_frame()` walks the box clockwise (top,
  right, bottom, left) and `draw_grail()` draws each grail one animation frame
  further along than the one before it, so the five frames travel around the frame
  as a wave instead of every grail glowing in step; the four corners are drawn
  once, by the top and the bottom row. The box is centered on the **scene**, not
  on the framebuffer: `display_compute_geometry()` shifts the picture down by half
  the difference between the two HUD bars so the scene looks centered on the
  screen, and this is the one screen with no HUD on it, so a box centered on the
  framebuffer sits 9 pixels low.

## Conventions

- A new `.c`/`.h` must be added to both `Makefile` and `CMakeLists.txt` (and to
  `tests/Makefile` if a test uses it). The two builds are separate on purpose.
- Keep both builds warning-free. `make` uses `-std=c99 -Wall`; the CMake build
  compiles the same sources with MSVC. `-Wmissing-prototypes` and
  `-Wstrict-prototypes` are clean, and every function that no header declares is
  `static`, so helpers stay file local.
- The tile categories and sprite indices are a single `enum` in `tile.h`, not
  `static const int`: a header full of those gives every translation unit its own
  copy of all 143.
- `assets/icon.{icns,ico,png}` are generated from `res/tiles/tile55.bmp`; do not
  hand-edit them, change the tile and rerun `make icon`.
- Two workflows. `.github/workflows/ci.yml` runs on every push to a branch and
  every pull request: `make EXTRA_CFLAGS=-Werror` and the headless tests on
  Linux (against SDL built from source at the version CMake fetches, cached,
  since Ubuntu has no SDL3 package) and macOS (Homebrew's), the tests again
  under ASan and UBSan, and the CMake/MSVC build on Windows. It does not
  package anything. `.github/workflows/release.yml` only runs on `v*` tags and
  manual dispatch. A tag builds the packages and
  publishes them as a release; the macOS bundle version comes from the tag name,
  so a new build is a new tag, not a moved one. The actions are on Node 24
  runtimes (`checkout` v7, `upload-artifact` v7, `download-artifact` v8,
  `cache` v6, `action-gh-release` v3).
- Linux is built on `ubuntu-22.04` and `ubuntu-22.04-arm` (glibc 2.35), as an
  x86_64 and an aarch64 `.tar.gz` and an AppImage of each.
  `scripts/package-linux-appimage.sh` makes the AppImage with `appimagetool`
  pinned to a release (not `continuous`), run with `APPIMAGE_EXTRACT_AND_RUN`
  since the runners have no FUSE; `res` sits next to the binary in `usr/bin`,
  because the game chdirs to its executable's directory. SDL is static and
  dlopens the desktop's own X11/Wayland and audio libraries, so nothing else
  goes in the AppDir. `assets/deadly-dave.desktop` is its desktop entry, and
  ships in the `.tar.gz` as well.
- The Windows job sets up the MSVC environment with its own `pwsh` step instead
  of `ilammy/msvc-dev-cmd`, a Node 20 action with no Node 24 release that warned
  on every run. The step enters the developer shell of the Visual Studio that
  ships on the runner and appends the variables it changes to `$GITHUB_ENV`, so
  `cmake`, `ninja` and `cl` find each other in the later steps. Keep it that way
  rather than bringing back an action on an old runtime.
- Build outputs are gitignored: `ddave`, `deadly-dave`, `Deadly Dave.app/`,
  `build/`, `dist/`, the test binaries, `tests/out.raw`, `*.dSYM/`,
  `.DS_Store`.
- `game.c` keeps the state machine, the drawing and the pause menu; the
  modules split out of it so far are `input.c`, `pacer.c` and `demo.c`. Give
  new self-contained logic a module of its own, with a pure, tested core where
  it can have one, rather than growing `game.c`.
