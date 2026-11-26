#!/usr/bin/env python3
"""Generate Markdown and LaTeX summary tables from docs/research/field-coder/data/."""

from __future__ import annotations

import json
from pathlib import Path
from typing import Any, Dict, List


PROJ_DIR = Path(__file__).resolve().parent.parent
DATA_DIR = PROJ_DIR / "data"
RESULTS_DIR = PROJ_DIR / "results"


def _fmt_num(val: Any, fmt: str = ".4f") -> str:
    if isinstance(val, (int, float)):
        return format(val, fmt)
    return str(val)


def build_theorem_table(theorem_data: Dict[str, Any]) -> str:
    lines = [
        "### Table 0: WSP Mathematical Proof Verification (`Float64`)",
        "",
        "| Theorem | Key Metric | Value | Passed |",
        "|---|---|---|---|",
    ]
    for th in theorem_data.get("theorems", []):
        name = th.get("theorem", "unknown")
        if "forward_rel_error_f64" in th:
            metric = "Forward & Fuse Rel Error"
            val = f"{th['forward_rel_error_f64']:.2e} / {th['fuse_rel_error_f64']:.2e}"
        elif "eckart_young_match_rel_error" in th:
            metric = "Eckart-Young Match / Energy"
            val = f"{th['eckart_young_match_rel_error']:.2e} / {th['energy_retained']:.4f}"
        else:
            metric = "Max Cosine / Norm Bound"
            val = f"{th.get('max_pairwise_cosine', 0.0):.4f} / {th.get('norm_bound_holds')}"
        lines.append(f"| {name} | {metric} | `{val}` | {th.get('passed')} |")
    return "\n".join(lines) + "\n"


def build_inspection_table(insp_data: Dict[str, Any]) -> str:
    lines = [
        "### Table 1: Modular Adapter Geometry & Cross-Domain Cosine Similarity",
        "",
        "| Adapter | Rank | Scale | Frobenius Norm | Mean Layer Erank |",
        "|---|---|---|---|---|",
    ]
    for name, info in insp_data.get("adapters", {}).items():
        lines.append(
            f"| `{name}` | {info['rank']} | {info['scale']:.2f} | "
            f"{info['total_frobenius_norm']:.4f} | {info['mean_layer_effective_rank']:.2f} |"
        )
    pairwise = insp_data.get("pairwise", {})
    if pairwise:
        lines.extend([
            "",
            "| Adapter Pair | Frobenius Cosine | Top-k Left Overlap | Top-k Right Overlap |",
            "|---|---|---|---|",
        ])
        for pair, pinfo in pairwise.items():
            lines.append(
                f"| `{pair}` | {pinfo['frobenius_cosine_similarity']:.4f} | "
                f"{pinfo['mean_top_k_left_subspace_overlap']:.4f} | "
                f"{pinfo['mean_top_k_right_subspace_overlap']:.4f} |"
            )
    return "\n".join(lines) + "\n"


def build_eval_table(eval_data: Dict[str, Any]) -> str:
    lines = [
        "### Table 2: Held-Out Evaluation Results",
        "",
        "| Model / Variant | Domain | Compile Pass@1 | Oracle Pass@1 | N |",
        "|---|---|---|---|---|",
    ]
    for row in eval_data.get("results", []):
        lines.append(
            f"| `{row.get('variant')}` | {row.get('domain', 'all')} | "
            f"{_fmt_num(row.get('compile_pass_at_1', 'pending'))} | "
            f"{_fmt_num(row.get('oracle_pass_at_1', 'pending'))} | {row.get('n', 0)} |"
        )
    return "\n".join(lines) + "\n"


def main() -> int:
    RESULTS_DIR.mkdir(parents=True, exist_ok=True)
    sections: List[str] = ["# Field Coder Auto-Generated Tables\n"]

    th_path = DATA_DIR / "wsp_theorem_metrics.json"
    if th_path.exists():
        sections.append(build_theorem_table(json.loads(th_path.read_text(encoding="utf-8"))))

    insp_path = DATA_DIR / "wsp_inspection.json"
    if insp_path.exists():
        sections.append(build_inspection_table(json.loads(insp_path.read_text(encoding="utf-8"))))

    eval_path = DATA_DIR / "eval_results.json"
    if eval_path.exists():
        sections.append(build_eval_table(json.loads(eval_path.read_text(encoding="utf-8"))))

    if len(sections) == 1:
        sections.append("No measured data files found in `data/` yet; run `scripts/run_all.sh`.\n")

    out_md = RESULTS_DIR / "tables.md"
    out_md.write_text("\n".join(sections), encoding="utf-8")
    print(f"Wrote {out_md}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
