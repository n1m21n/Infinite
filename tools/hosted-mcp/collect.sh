#!/usr/bin/env bash
# Copies what the built engine needs to run out of a build tree: collect.sh <build dir> <out dir>
set -euo pipefail
build="$1"; out="$2"
mkdir -p "$out/lib"
cp "$build/Infinite" "$out/Infinite"
strip "$out/Infinite"
for d in Resources assets; do [ -d "$build/$d" ] && cp -a "$build/$d" "$out/$d"; done
# Every library that does not come from the distribution, under the name the loader asks for.
ldd "$build/Infinite" | awk '$2 == "=>" && $3 !~ /^\/(usr\/)?lib/ { print $1, $3 }' | while read -r name path; do
  cp -L "$path" "$out/lib/$name"
done
