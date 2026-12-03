#!/bin/bash
# Renders the views of docs/csim_progress.md with the chip simulator of a
# commit: the Quake scene of the current examples/quake, built against the
# Glide and the simulator of that commit.
#
#   tools/csim_progress/render_version.sh <commit> <version> <maps> <output> [<detail>]
#
# <maps> is a directory with lq_e0m1.bsp, lq_e0m6.bsp, lq_e0m8.bsp and
# palette.lmp of LibreQuake (lite.zip of the release, id1/pak0.pak).
# <detail> is what the simulator of the commit can draw: gouraud, one-tmu
# or two-tmus, the default.
# Writes <output>/v<version>_temple.png, _tech_base.png and _hell.png.
# Needs the build tools of a BUILD_HAL_CSIM build.
set -euo pipefail

if [ $# -ne 4 ] && [ $# -ne 5 ]; then
  sed -n '2,13p' "$0" >&2
  exit 2
fi
commit=$1
version=$2
maps=$(cd "$3" && pwd)
output=$(mkdir -p "$4" && cd "$4" && pwd)
detail=${5:-two-tmus}

repo=$(git -C "$(dirname "$0")" rev-parse --show-toplevel)
work=$(mktemp -d)
trap 'git -C "$repo" worktree remove --force "$work/src" > /dev/null 2>&1 || true; rm -rf "$work"' EXIT

git -C "$repo" worktree add --detach "$work/src" "$commit" > /dev/null
mkdir "$work/src/csim_views"
cp "$repo"/tools/csim_progress/{CMakeLists.txt,render_views.cpp} "$work/src/csim_views/"
cp "$repo"/examples/quake/{bsp.h,bsp.cpp,quake_scene.h,quake_scene.cpp} "$work/src/csim_views/"
echo 'add_subdirectory(csim_views)' >> "$work/src/CMakeLists.txt"

# The build number header of Glide, generated like in the CI.
src=$work/src/glide3x/h5/glide3/src
cmake -S "$src/fxbldno_tool" -B "$work/fxbldno" > /dev/null
cmake --build "$work/fxbldno" > /dev/null
"$work/fxbldno/fxbldno" > "$src/fxbldno.h"

cmake -S "$work/src" -B "$work/build" -DCMAKE_BUILD_TYPE=Release -DBUILD_HAL_CSIM=ON > "$work/configure.log" 2>&1 ||
  { tail -20 "$work/configure.log" >&2; exit 1; }
cmake --build "$work/build" --target render_views --parallel 4 > "$work/build.log" 2>&1 ||
  { grep -E -A6 -i "error" "$work/build.log" | head -40 >&2; exit 1; }

program=$(find "$work/build" -name render_views -type f -perm -u+x | head -1)
CSIM_WINDOW=0 "$program" "$maps" "$output/v${version}_" "$detail"
