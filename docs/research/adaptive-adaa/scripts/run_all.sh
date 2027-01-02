#!/usr/bin/env bash
set -euo pipefail
DIR="$(cd "$(dirname "$0")/.." && pwd)"
ROOT="$(cd "$DIR/../../.." && pwd)"
mkdir -p "$DIR/data"
clang++ -std=c++20 -O3 -I"$ROOT/src" "$DIR/scripts/bench_adaa.cpp" -o /tmp/adaptive_adaa_bench
clang++ -std=c++20 -O3 -I"$ROOT/src" "$DIR/scripts/eval_heldout.cpp" -o /tmp/adaptive_adaa_heldout
/tmp/adaptive_adaa_bench "$DIR/data"
/tmp/adaptive_adaa_heldout "$DIR/data"
echo "Done. Outputs in $DIR/data"
