#!/bin/bash
# Plays a scene script in the test game and saves what it shows.
#
#   bash Tools/test_harness/run_scene.sh <scene.lua> <out dir> [every] [from] [to]
#
#   every  frames between stills (60 fps clock; default 30 = two a second)
#   from   seconds after the scene starts to begin taking stills (default 0)
#   to     seconds after the scene starts to stop and quit (default: when the
#          scene ends)
#
# Stills are <out dir>/<seconds>.png, plus sheet.jpg with the first 24 of them.
# The game's output goes to <out dir>/run.log (TOUR / TSTATE lines, and the scene's own).
# Other settings are environment variables (README.md): T_FILM=<file.mp4> for a
# video instead of stills, T_STAY=1 to keep running after the scene ends, ...
#
# The game runs in build/test_harness/run/, a copy of Redist/ whose folders link
# back to the real ones. Data/Scripts, Saves and the loose files are real copies,
# so the run cannot change your scripts, saves, settings or logs.
set -e
if [ $# -lt 2 ]; then
    sed -n '2,20p' "$0"
    exit 1
fi
REPO="$(cd "$(dirname "$0")/../.." && pwd)"
HERE="$REPO/Tools/test_harness"
OUT="$REPO/build/test_harness"
SCENE="$(realpath "$1")"
SHOTS="$(realpath -m "$2")"
EVERY="${3:-30}"
FROM="${4:-0}"
TO="${5:-99999}"

if [ ! -x "$OUT/tgame" ]; then
    echo "Build the test game first: bash Tools/test_harness/build_test_game.sh" >&2
    exit 1
fi

# Fresh run folder.
RUN="$OUT/run"
rm -rf "$RUN"
mkdir -p "$RUN/Data"
for entry in "$REPO/Redist"/*; do
    name="$(basename "$entry")"
    if [ "$name" = Data ] || [ "$name" = Saves ]; then
        continue
    elif [ -d "$entry" ]; then
        ln -s "$entry" "$RUN/$name"
    else
        cp -p "$entry" "$RUN/$name"
    fi
done
[ -d "$REPO/Redist/Saves" ] && cp -rpL "$REPO/Redist/Saves" "$RUN/Saves"
for entry in "$REPO/Redist/Data"/*; do
    name="$(basename "$entry")"
    if [ "$name" = Scripts ]; then
        cp -rpL "$entry" "$RUN/Data/Scripts"
    elif [ -d "$entry" ]; then
        ln -s "$entry" "$RUN/Data/$name"
    else
        cp -p "$entry" "$RUN/Data/$name"
    fi
done
# The scene plays as the release tour, which the harness starts by itself.
cp "$SCENE" "$RUN/Data/Scripts/utility_release_tour.lua"
# The game looks for some files (the glass shader) next to its own executable, so
# the test game runs from in here too. A copy: a symlink would resolve back out.
cp -p "$OUT/tgame" "$RUN/tgame"

rm -rf "$SHOTS"
mkdir -p "$SHOTS"
cd "$RUN"
export T_EVERY="$EVERY" T_FROM="$FROM" T_TO="$TO" T_OUT="$SHOTS"
# Headless when xvfb-run is there; otherwise the window shows on screen.
if command -v xvfb-run > /dev/null; then
    xvfb-run -a -s "-screen 0 1280x720x24" "$RUN/tgame" > "$SHOTS/run.log" 2>&1 || true
else
    "$RUN/tgame" > "$SHOTS/run.log" 2>&1 || true
fi
grep -aE '^TOUR|LUA ERR|attempt to' "$SHOTS/run.log" | tail -5 || true
python3 "$HERE/contact_sheet.py" "$SHOTS" || true
