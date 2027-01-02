#!/usr/bin/env bash
set -euo pipefail
DIR="$(cd "$(dirname "$0")/.." && pwd)"
ROOT="$(cd "$DIR/../../.." && pwd)"
mkdir -p "$DIR/data"
clang++ -std=c++20 -O3 -I"$ROOT/src" "$DIR/scripts/bench_coarsen.cpp" "$ROOT/src/audio/dsp/MeshModalSolver.cpp" -o /tmp/ima_bench_coarsen
/tmp/ima_bench_coarsen calibration "$DIR/data/phase0-calibration.csv"
/tmp/ima_bench_coarsen heldout "$DIR/data/phase1-heldout.csv" 1e-2
echo "Done. Outputs in $DIR/data"
