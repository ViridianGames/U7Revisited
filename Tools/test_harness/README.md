# Test harness

Runs the game by itself, plays a Lua scene and saves stills or a video of it, so
a change can be checked by looking at it without playing. Linux only.

```
bash Tools/test_harness/build_test_game.sh
bash Tools/test_harness/run_scene.sh Tools/test_harness/scene_template.lua build/test_harness/shots/example
```

Look at `build/test_harness/shots/example/sheet.jpg` and `run.log`.

If the link can't find `-lGL` (no OpenGL development package), point it at the
library: `GL=/usr/lib/x86_64-linux-gnu/libGL.so.1 bash Tools/test_harness/build_test_game.sh`.

## How it works

- `build_test_game.sh` copies `Source/` to `build/test_harness/src/`, adds the
  test hooks to the copy (`apply_test_hooks.py`) and builds `build/test_harness/tgame`
  with `harness.cpp` linked in. The real `Source/` is never changed. Only changed
  files are rebuilt.
- The link wraps raylib's `GetTime`, `GetFrameTime`, `SetTargetFPS` and
  `EndDrawing`: the game runs on a fixed 60 fps clock, whatever the real frame
  rate, so runs repeat and a slow headless run still gives smooth results.
- The hooks take the title screen straight into sandbox mode. A second later the
  harness starts the "release tour", which in the run folder is your scene.
  When the scene ends, the game quits.
- `run_scene.sh` runs the game in `build/test_harness/run/`, a copy of `Redist/`.
  Its folders link back to the real ones, but `Data/Scripts`, `Saves` and the
  loose files (settings, logs) are real copies. A run can't change your scripts,
  saves or settings. A script edited in `Redist/Data/Scripts` is picked up on
  the next run.
- With `xvfb-run` installed (`sudo apt install xvfb`) the game runs headless at
  1280x720; without it, the window opens on screen. Fullscreen or a different
  resolution in `Data/engine.cfg` carries over.

## Writing a scene

Copy `scene_template.lua`. A scene is a function `utility_release_tour()` that
can use any Lua the game registers (`Redist/Data/Scripts/u7_engine_api.lua`).
The release tour script's camera helpers (`fly`, `cut_to`, `open_roof`, ...)
work the same way.

- Print test results with `io.stderr:write("MYTAG ...\n")` and grep `run.log`.
- `wait(seconds)` is game time on the fixed clock.
- To test the release tour itself, run it directly:
  `bash Tools/test_harness/run_scene.sh Redist/Data/Scripts/utility_release_tour.lua <out>`
  (set its `ONLY_STOP` for one stop).

## Settings (environment variables)

| Variable | Effect |
| --- | --- |
| `T_EVERY`, `T_FROM`, `T_TO` | set by `run_scene.sh`'s arguments: frames between stills, and the seconds to start and stop |
| `T_FILM=out.mp4` | a 30 fps video instead of stills (needs ffmpeg) |
| `T_STAY=1` | keep running after the scene ends (until `T_TO`) |
| `T_WAIT=n` | frames in sandbox mode before the scene starts (default 60) |
| `T_NORMAL_FIRST=1` | start a normal new game (intro included) instead of sandbox mode |
| `T_LOADTEST=1` | go through Load Game: close the screen once, then load slot 0 |
| `T_MAKESAVE=1` | save to slot 0 ten seconds in (in the run folder's own `Saves`) |
| `T_SAVECHECK=1` | when the scene ends, save, load back and compare the world; the result is a `TSTATE save check` line in `run.log`, details in the run folder's `runlog.txt` |
| `T_DUMP=1` | write `objects.csv` and `walkable.bin` (3072x3072 bytes) to the out dir and quit |
| `T_CLICK=n` | click through conversations, a line every n frames (each line is also written to `run.log`) |
| `T_JITTER=1` | make the clock slightly uneven, as in the real game, to catch jerky movement |
| `T_CAMLOG=1` | write a `CAM` line to `run.log` for every frame: its number, the angle seen, the angle the game believes, target x and z, zoom |
| `T_INPUT="R,900,360,2,5;W,0,0,6,8"` | hold a mouse button (`L`, `R`, `M`) or a letter key: which, pointer x and y (ignored for keys), from and to in seconds after the scene starts; `;` between entries. Also writes a `WALK` line (where the Avatar is, and how far the farthest companion) ten times a second. The scene must have ended for the game to take input, so add `T_STAY=1` |
| `T_FROM_BOOT=1` | take stills from the first frame, not from the scene's start |

Lua `t_main_menu()` opens Options, flips its tabs and presses Back to Main Menu;
the title then starts a normal new game. Lua `t_advance_hours(n)` moves the game
clock on by n hours, the date included.

`run.log` gets a `TSTATE` line every two seconds (mode, party, hour, object
count, input and combat state) and `TOUR start` / `TOUR end` lines.

## When the hooks stop applying

`apply_test_hooks.py` inserts its code at fixed lines in `Geist/Engine.cpp`, `MainState.cpp`,
`TitleState.cpp`, `LoadSaveState.cpp`, `OptionsState.cpp`, `ConversationState.cpp` and
`U7LuaFuncs.cpp`.
When one of those lines changes, it stops and prints the anchor it couldn't
find; update that anchor in the script to the new line.
