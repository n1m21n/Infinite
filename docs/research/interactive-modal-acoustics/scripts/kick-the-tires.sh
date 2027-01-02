#!/usr/bin/env bash
set -euo pipefail
DIR="$(cd "$(dirname "$0")/.." && pwd)"
bash "$DIR/scripts/run_all.sh"
python3 "$DIR/../../../tools/research/research_lint.py" "$DIR"
echo "kick-the-tires: PASS"
