# U7Revisited: notes for Claude

Ultima VII: Revisited is a replacement engine for Ultima VII: The Black Gate.
C++17 on raylib 5 and Lua 5.4 (the Geist engine), BSD licensed. Public repo:
ViridianGames/U7Revisited, default branch `master`.

## Hard rules

- **Never commit or push.** Leave every change uncommitted; Anthony does all
  commits and pushes. That includes merges: when merging a PR, stop before
  `git commit` and say what was resolved.
- When asked to plan, change nothing until told to go ahead.
- Keep line endings as each file has them. Some files are CRLF (`Main.cpp`,
  `MainState.h`, `U7Gump.cpp`, `ConversationState.cpp` and others); most are LF.
  Check with `file` before editing and never convert a whole file.
- Ask before long full-game test runs.

## Goal

Run as close to the original game as possible, apart from deliberate
improvements. When behaviour is in question, the original is the reference:

- the usecode disassembly: `Redist/Data/usecode.dis`
- Exult: `~/repos/exult`
- the Kitrinx Ultima7_Decomp (https://github.com/Kitrinx/Ultima7_Decomp), treated
  as the original's source; where it differs from Exult, follow the decomp
- original game data: `~/repos/U7/STATIC` (usecode in `STATIC/USECODE`), and a
  copy in `Redist/Data/U7` (not in git)

Not wanted: the original's copy-protection quizzes.

## Code style (C/C++)

Allman braces: the opening brace on its own line, lined up with the closing one.
A very simple one-statement block gets no braces, with the statement on the
next line, indented:

```cpp
if (x)
    foo();

for (int i = 0; i < n; ++i)
{
    a();
    b();
}
```

Comments say what the code does and why, in plain words.

## Layout

- `Source/` C++ engine; `Source/Geist/` the engine framework; `Source/Ghost/`
  the GUI editor
- `Redist/` the run folder: the game runs with this as its working directory
- `Redist/Data/Scripts/` Lua scripts converted from the original usecode;
  `u7_engine_api.lua` documents every Lua function the engine registers
- `Redist/Data/shapetable.dat` per-shape, per-frame draw settings (made with the
  shape editor, F1 in sandbox mode)
- `Redist/Saves/` JSON saves; `Redist/runlog.txt` the run log
- `Tests/` unit tests; `Tools/` Python helpers (walk sheets, localization, the
  test harness)

## Building and testing

CMake (CLion uses `cmake-build-debug` / `cmake-build-release`). The game, Ghost
and the test programs are all written to `Redist/`.

```
cmake --build cmake-build-release --target U7Revisited -j
cd cmake-build-release && ctest --output-on-failure
```

Tests: `PathfindingTests`, `SaveTests`, `EngineHooksTests`, `UsecodeArgsTests`
(registered with CTest) and `ScriptTests`. Run them after changing headers they
include, and after changing pathfinding, saving or objects.

A new `.cpp` file has to be added to every build: `CMakeLists.txt`,
`meson.build`, and `U7Revisited.vcxproj` (+ `.vcxproj.filters`).

For watching the game do something without playing it (a scripted scene with
screenshots or a video), see `Tools/test_harness/README.md`.

## Lua scripts

- Script number = usecode function - 0x500 (decimal) for ids >= 0x800;
  NPC n's script is function 0x400 + n.
- The scripts were converted from usecode by an LLM years ago. Known kinds of
  mistakes, found and fixed one script at a time:
  - inverted flag tests, especially conversation topic gates
  - 0 is truthy in Lua: `if x then` is true for 0
  - usecode pushes arguments last-first, so converted calls can have their
    arguments reversed
  - variables concatenated inside a string literal (`"\" .. var_0000 .. \""`)
- NPC references are negative numbers; 356 (or -356) is the Avatar.
  `get_npc_name` returns an object id.
- `get_item_flag` returns a boolean.
- A script array for `execute_usecode_array` is stored in reverse order and
  reversed by the engine.

## Engine facts worth knowing

- `RNG::RandomRange(unsigned, unsigned)` is inclusive and takes unsigned
  arguments: for a signed range, pick 0..2n and subtract n.
- Activities: 7 tend shop, 11 loiter, 12 wander, 14 sleep, 15 wait, 17 graze,
  29 patrol.
- Shapes drawn as 3D models (shapetable draw type 3) ignore their shape frames.
  To play a model's own clip from its start, use `play_model_animation` (with an
  optional held loop); the red moongate (157) works this way.
- raylib samples glTF animations at one frame per 17 ms.
- `MONSTERS.DAT` records are 25 bytes; byte 9 holds the flags (bit 0 fly, bit 1
  swim).

## Design decisions

- NPC pathing: A* with good costs, not the original's wall-following.
- Every NPC should update everywhere, not only near the player (this also helps
  planned multiplayer).
- Turn-based combat: higher-DEX combatants get more turns, party and enemy turns
  interleaved by the DEX difference.
- Equipping checks weight only, never volume.
- Usecode experience rewards are halved per party member, as in the original.
- Level-ups are announced in the console:
  "<name> has reached level <level>, and has <points> training points!"

## Pull requests

Contributors send PRs; Anthony reviews and integrates them. To review one:

```
git fetch origin pull/<n>/head:pr-<n>
git merge-tree --write-tree --name-only master pr-<n>   # shows conflicts without touching the tree
```

Check that what the PR calls still exists on master, that its key bindings do
not collide, and that it builds. Then merge with `git merge pr-<n>`, resolve, and
stop before committing (uncommitted work in the same files has to be committed
or stashed by Anthony first).
