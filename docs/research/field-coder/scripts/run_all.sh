#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJ_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"
REPO_ROOT="$(cd "${PROJ_DIR}/../../.." && pwd)"
PYTHON_BIN="${PYTHON_BIN:-${REPO_ROOT}/build/field-coder/.venv/bin/python}"

if [ ! -x "${PYTHON_BIN}" ]; then
  PYTHON_BIN="$(command -v python3)"
fi

OUT_DATA="${PROJ_DIR}/data"
mkdir -p "${OUT_DATA}" "${PROJ_DIR}/results"

echo "==> [1/4] Running formal numerical proofs -> data/wsp_theorem_metrics.json"
"${PYTHON_BIN}" "${PROJ_DIR}/proofs/wsp_svd_theorem.py" --out-json "${OUT_DATA}/wsp_theorem_metrics.json"

echo "==> [2/4] Inspecting trained MLX adapters if present"
ADAPTER_ROOT="${ADAPTER_ROOT:-${REPO_ROOT}/build/field-coder/adapters_mlx}"
if [ -d "${ADAPTER_ROOT}/sound" ] && [ -d "${ADAPTER_ROOT}/visual" ] && [ -d "${ADAPTER_ROOT}/3d" ] && [ -d "${ADAPTER_ROOT}/graph" ]; then
  "${PYTHON_BIN}" "${REPO_ROOT}/tools/field-coder/wsp.py" inspect \
    "${ADAPTER_ROOT}/sound" "${ADAPTER_ROOT}/visual" "${ADAPTER_ROOT}/3d" "${ADAPTER_ROOT}/graph" \
    --out-json "${OUT_DATA}/wsp_inspection.json"
else
  echo "    (No trained adapters in ${ADAPTER_ROOT}; skipping live adapter inspection.)"
fi

echo "==> [3/4] Building tables & figures"
"${PYTHON_BIN}" "${PROJ_DIR}/scripts/build_tables.py"
"${PYTHON_BIN}" "${PROJ_DIR}/scripts/plot_figures.py"

echo "==> [4/4] Running research_lint"
"${PYTHON_BIN}" "${REPO_ROOT}/tools/research/research_lint.py" "${PROJ_DIR}"
