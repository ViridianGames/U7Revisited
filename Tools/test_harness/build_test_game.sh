#!/bin/bash
# Builds the test game: a copy of Source/ with the test hooks, linked with
# harness.cpp and a fixed 60 fps clock. Linux only (GNU ld's --wrap).
#
#   bash Tools/test_harness/build_test_game.sh
#
# Everything goes under build/test_harness/ (ignored by git); the real Source/
# is never touched. Rebuilds only what changed, headers included.
set -e
REPO="$(cd "$(dirname "$0")/../.." && pwd)"
HERE="$REPO/Tools/test_harness"
OUT="$REPO/build/test_harness"
mkdir -p "$OUT/src" "$OUT/obj"

for lib in ThirdParty/lua/src/liblua.a ThirdParty/raylib/lib/libraylib.a; do
    if [ ! -f "$REPO/$lib" ]; then
        echo "Missing $lib (it is not in git): build it first, or copy it from a CMake build." >&2
        exit 1
    fi
done

# Mirror Source/ (rsync keeps the times of unchanged files, so make skips them),
# then patch the copy. Patched files are rewritten each time and rebuild.
if command -v rsync > /dev/null; then
    rsync -a --delete "$REPO/Source/" "$OUT/src/Source/"
else
    # Copies only files newer than the copy's (which also leaves the patched
    # files alone until their originals change).
    mkdir -p "$OUT/src/Source"
    cp -a -u "$REPO/Source/." "$OUT/src/Source/"
fi
cp "$REPO/CMakeLists.txt" "$OUT/src/"
ln -sfn "$REPO/ThirdParty" "$OUT/src/ThirdParty"
python3 "$HERE/apply_test_hooks.py" "$OUT/src/Source"

# The game's sources, as CMakeLists.txt lists them.
SOURCES=$(sed -n '/^set(SOURCES/,/^)/p' "$OUT/src/CMakeLists.txt" | tr -d '\r' | grep -o 'Source/[^ )]*\.cpp')
if [ -z "$SOURCES" ]; then
    echo "Could not read the source list from CMakeLists.txt" >&2
    exit 1
fi
echo "$SOURCES" > "$OUT/sources.txt"

make -s -C "$OUT/src" -f "$HERE/harness.mk" -j"$(nproc)" \
    OBJ="$OUT/obj" HARNESS="$HERE/harness.cpp" BIN="$OUT/tgame" SOURCES="$SOURCES"
echo "Built $OUT/tgame"
