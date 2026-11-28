#!/usr/bin/env python3
"""Generate SVG (or matplotlib PNG) figures from docs/research/field-coder/data/."""

from __future__ import annotations

import json
from pathlib import Path
from typing import Dict, List


PROJ_DIR = Path(__file__).resolve().parent.parent
DATA_DIR = PROJ_DIR / "data"
RESULTS_DIR = PROJ_DIR / "results"


def _write_bar_svg(title: str, items: List[tuple[str, float]], out_svg: Path) -> None:
    width, height = 680, 60 + 38 * max(1, len(items))
    max_val = max((abs(v) for _, v in items), default=1.0) or 1.0
    lines = [
        f'<svg xmlns="http://www.w3.org/2000/svg" width="{width}" height="{height}" viewBox="0 0 {width} {height}">',
        '<rect width="100%" height="100%" fill="#faf9f5"/>',
        f'<text x="20" y="30" font-family="ui-monospace, monospace" font-size="15" font-weight="bold" fill="#18181b">{title}</text>',
    ]
    for idx, (label, val) in enumerate(items):
        y = 55 + idx * 38
        bar_w = int(340 * (abs(val) / max_val))
        lines.append(f'<text x="20" y="{y + 18}" font-family="ui-monospace, monospace" font-size="12" fill="#27272a">{label[:30]}</text>')
        lines.append(f'<rect x="260" y="{y + 4}" width="{max(bar_w, 2)}" height="20" rx="3" fill="#2563eb"/>')
        lines.append(f'<text x="{268 + bar_w}" y="{y + 18}" font-family="ui-monospace, monospace" font-size="12" fill="#27272a">{val:.4f}</text>')
    lines.append("</svg>")
    out_svg.write_text("\n".join(lines), encoding="utf-8")


def main() -> int:
    RESULTS_DIR.mkdir(parents=True, exist_ok=True)
    generated: List[str] = []

    insp_path = DATA_DIR / "wsp_inspection.json"
    if insp_path.exists():
        insp: Dict = json.loads(insp_path.read_text(encoding="utf-8"))
        norms = [(k, float(v["total_frobenius_norm"])) for k, v in insp.get("adapters", {}).items()]
        if norms:
            out_svg = RESULTS_DIR / "adapter_frobenius_norms.svg"
            _write_bar_svg("Modular LoRA Frobenius Norms", norms, out_svg)
            generated.append(str(out_svg))

        cos_items = [
            (k, float(v["frobenius_cosine_similarity"]))
            for k, v in insp.get("pairwise", {}).items()
        ]
        if cos_items:
            out_svg = RESULTS_DIR / "pairwise_cosine_similarity.svg"
            _write_bar_svg("Pairwise LoRA Frobenius Cosine Similarity", cos_items, out_svg)
            generated.append(str(out_svg))

    th_path = DATA_DIR / "wsp_theorem_metrics.json"
    if th_path.exists():
        th: Dict = json.loads(th_path.read_text(encoding="utf-8"))
        t2 = next((t for t in th.get("theorems", []) if "energy_retained" in t), None)
        if t2:
            items = [
                ("Energy Retained (r=32)", float(t2["energy_retained"])),
                ("Float32 Cast Drift", float(t2["float32_cast_rel_drift"])),
            ]
            out_svg = RESULTS_DIR / "theorem_metrics.svg"
            _write_bar_svg("WSP Theorem 2 Verification Metrics", items, out_svg)
            generated.append(str(out_svg))

    eval_path = DATA_DIR / "eval_results.json"
    if eval_path.exists():
        ev: Dict = json.loads(eval_path.read_text(encoding="utf-8"))
        all_rows = [r for r in ev.get("results", []) if r.get("domain") == "all"]
        if all_rows:
            ora_items = [(str(r["variant"]), float(r["oracle_pass_at_1"])) for r in all_rows]
            out_svg = RESULTS_DIR / "oracle_pass_by_arm.svg"
            _write_bar_svg("Held-Out Oracle Pass@1 Across Benchmark Arms (N=80)", ora_items, out_svg)
            generated.append(str(out_svg))

            comp_items = [(str(r["variant"]), float(r["compile_pass_at_1"])) for r in all_rows]
            out_svg_c = RESULTS_DIR / "compile_pass_by_arm.svg"
            _write_bar_svg("Held-Out Compile Pass@1 Across Benchmark Arms (N=80)", comp_items, out_svg_c)
            generated.append(str(out_svg_c))

    print(f"Generated {len(generated)} figure(s): {generated}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
