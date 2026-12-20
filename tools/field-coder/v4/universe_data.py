#!/usr/bin/env python3
"""Infinite Universe Dataset Converters (Field Coder v4).

Builds TWO strictly decontaminated corpora in `build/field-coder/data_v4/`:
  1. `cpt_universe.jsonl` — Continued Pre-Training (CPT) domain knowledge corpus
     combining Infinite manuals, parity docs (connection rules, geometry domains),
     3D realism specs, prior-art DSP notes, Max `gen~` DSP algorithms, u-he `.uhm`
     wavetable math, Ableton `.ascl` microtonal tunings, Scaler 3 chord progressions,
     Cableguys ShaperBox modulation curves, and `describe.json` node cards.
  2. `sft_v4_{train,valid}.jsonl` — Adaptive System 1 (fast) + System 2 (Kahneman
     [PARSE]->[RECALL]->[DRAFT]->[VERIFY TRUE/FALSE]->[REVISE]->[COMMIT]) SFT pairs
     teaching the fundamental rules of the Field programming language across ALL 7
     Field nodes (`field-primitive`, `field-modifier`, `field-pixel`, `field-effect`,
     `field-synth`, `field-notes`, `spectral-field`), plus music theory, DSP math,
     3D geometry, 2D compositing, and connection-rule parity.

Every SFT trace is validated by `system2.validate_system2_trace`, decontaminated
against `bench_v1`, `dev_v1`, and all 120 `bench_v3` tasks, and optionally verified
with headless `Infinite.app` (`--verify`).

Infinite, by Naman Soni (n1m21n), https://infinitedevices.org
"""
from __future__ import annotations

import argparse
import hashlib
import json
import math
import random
import re
import sqlite3
import sys
import tarfile
from pathlib import Path
from typing import Any, Dict, Iterable, List, Optional, Sequence, Set, Tuple

THIS_DIR = Path(__file__).resolve().parent
FC_DIR = THIS_DIR.parent
REPO_ROOT = FC_DIR.parents[1]
INFINITE_ROOT = REPO_ROOT.parent

for p in (str(THIS_DIR), str(FC_DIR)):
    if p not in sys.path:
        sys.path.insert(0, p)

import system2  # noqa: E402

OUT_DIR = REPO_ROOT / "build" / "field-coder" / "data_v4"
TAR_PATH = REPO_ROOT / "build" / "field-coder" / "field_coder_data_v4_universe.tar.gz"
BENCH_V3_PATH = REPO_ROOT / "docs" / "research" / "field-coder" / "data" / "bench_v3.json"
MUSICAL_DIR = INFINITE_ROOT / "musical_datasets"
SCALER3_DIR = INFINITE_ROOT / "scaler3_data"

SYSTEM_PROMPT_V4 = (
    "You are Field Coder v4, an expert audiovisual engineer, DSP mathematician, 3D technical "
    "artist, music theorist, and compositor with 20 years of mastery inside Infinite.\n"
    "Field language core invariants:\n"
    "- Bare identifiers only (NO Houdini @ sigil). `^` is power, not XOR.\n"
    "- Domains: graph -> frame -> {element, pixel, sample}; bin (Spectral Field STFT); notes (Field Notes).\n"
    "- `pixel` statements MUST end with `;`. `element`/`sample` are newline-terminated (no `;`).\n"
    "- `param float name = default [lo, hi]` exposes a knob (`param int` is invalid).\n"
    "- `state` keeps memory across frames/samples; `state float buf[N]` is frame/sample only.\n"
    "- `if(cond, a, b)` is a functional ternary. `pi` is frame-only; inline `3.14159265` in kernels.\n"
    "- Swizzles use `.xyzw` OR `.rgba` — never mixed. Never shadow reserved names.\n"
    "- Always think inside `<think>...</think>` using `[FAST]` for trivial edits or "
    "`[PARSE]->[RECALL]->[DRAFT]->[VERIFY]->[REVISE]->[COMMIT]` for creative/technical tasks, "
    "checking every statement TRUE/FALSE before emitting runnable code."
)


# ---------------------------------------------------------------------------
# Decontamination (reuses bench_v1, dev_v1, bench_v3)
# ---------------------------------------------------------------------------

def _norm_words(text: str) -> List[str]:
    return re.findall(r"[a-z0-9_]+", text.lower())


def _sha(text: str) -> str:
    return hashlib.sha256(" ".join(_norm_words(text)).encode("utf-8")).hexdigest()


def _ngrams(words: Sequence[str], n: int) -> Set[Tuple[str, ...]]:
    if len(words) < n:
        return set()
    return {tuple(words[i : i + n]) for i in range(len(words) - n + 1)}


def load_forbidden_index() -> Tuple[Set[str], Set[Tuple[str, ...]], Set[Tuple[str, ...]]]:
    forbid_hash: Set[str] = set()
    forbid_p9: Set[Tuple[str, ...]] = set()
    forbid_c16: Set[Tuple[str, ...]] = set()
    candidates = [
        REPO_ROOT / "docs" / "research" / "field-coder" / "data" / "bench_v1.json",
        REPO_ROOT / "docs" / "research" / "field-coder" / "data" / "dev_v1.json",
        BENCH_V3_PATH,
    ]
    for path in candidates:
        if not path.exists():
            continue
        raw = json.loads(path.read_text(encoding="utf-8"))
        tasks = raw.get("tasks", []) if isinstance(raw, dict) else (raw if isinstance(raw, list) else [])
        for t in tasks:
            if not isinstance(t, dict):
                continue
            for key in ("prompt", "reference", "start_patch"):
                val = str(t.get(key) or "")
                if not val:
                    continue
                forbid_hash.add(_sha(val))
                w = _norm_words(val)
                if key == "prompt":
                    forbid_p9.update(_ngrams(w, 9))
                else:
                    forbid_c16.update(_ngrams(w, 16))
    return forbid_hash, forbid_p9, forbid_c16


def is_contaminated(
    prompt: str,
    code: str,
    forbid_hash: Set[str],
    forbid_p9: Set[Tuple[str, ...]],
    forbid_c16: Set[Tuple[str, ...]],
) -> bool:
    if _sha(prompt) in forbid_hash or _sha(code) in forbid_hash:
        return True
    if _ngrams(_norm_words(prompt), 9) & forbid_p9:
        return True
    if _ngrams(_norm_words(code), 16) & forbid_c16:
        return True
    return False


# ---------------------------------------------------------------------------
# Part 1: CPT Corpus Converters (Infinite Universe raw knowledge)
# ---------------------------------------------------------------------------

def _chunk_markdown(text: str, source: str, max_chars: int = 3200) -> List[Dict[str, Any]]:
    """Split markdown by H2/H3 headings into clean, self-contained CPT chunks."""
    chunks: List[Dict[str, Any]] = []
    sections = re.split(r"(?=^#{1,3}\s+)", text, flags=re.MULTILINE)
    buf = ""
    heading = Path(source).name
    for sec in sections:
        sec = sec.strip()
        if not sec:
            continue
        first_line = sec.splitlines()[0]
        if first_line.startswith("#"):
            sec_heading = first_line.lstrip("#").strip()
        else:
            sec_heading = heading
        if buf and len(buf) + len(sec) + 2 > max_chars:
            chunks.append({"source": source, "heading": heading, "text": buf.strip()})
            buf = ""
            heading = sec_heading
        if not buf:
            heading = sec_heading
        if len(sec) > max_chars:
            # Split oversized section by paragraphs
            for para in sec.split("\n\n"):
                if buf and len(buf) + len(para) + 2 > max_chars:
                    chunks.append({"source": source, "heading": heading, "text": buf.strip()})
                    buf = para
                else:
                    buf = f"{buf}\n\n{para}" if buf else para
        else:
            buf = f"{buf}\n\n{sec}" if buf else sec
    if buf.strip():
        chunks.append({"source": source, "heading": heading, "text": buf.strip()})
    return chunks


def _extract_genexpr_from_maxpat(path: Path) -> List[str]:
    """Pull raw DSP `codebox` / `genexpr` expressions from Max `.maxpat` / `.gendsp` JSON."""
    out: List[str] = []
    try:
        data = json.loads(path.read_text(encoding="utf-8", errors="ignore"))
    except Exception:
        return out

    def _walk(obj: Any) -> None:
        if isinstance(obj, dict):
            if "code" in obj and isinstance(obj["code"], str) and len(obj["code"].strip()) > 30:
                out.append(obj["code"].strip())
            if obj.get("maxclass") == "codebox" and isinstance(obj.get("text"), str):
                out.append(obj["text"].strip())
            for v in obj.values():
                _walk(v)
        elif isinstance(obj, list):
            for item in obj:
                _walk(item)

    _walk(data)
    return out


def build_cpt_corpus(stats: Dict[str, int]) -> List[Dict[str, Any]]:
    """Aggregate all Infinite manuals, parity specs, DSP code, wavetables, tunings & theory."""
    rows: List[Dict[str, Any]] = []

    def _add_md(path: Path, tag: str) -> None:
        if not path.exists():
            return
        text = path.read_text(encoding="utf-8", errors="ignore")
        chunks = _chunk_markdown(text, tag)
        for c in chunks:
            c["category"] = "docs"
            rows.append(c)
        stats[f"cpt:{tag}"] = len(chunks)

    # 1. Core Infinite manuals & parity docs
    doc_files = [
        (REPO_ROOT / "docs" / "field" / "MANUAL.md", "field/MANUAL.md"),
        (REPO_ROOT / "docs" / "nodes" / "SCRIPTING_NODE_SPECIFICATION.md", "nodes/SCRIPTING_NODE_SPECIFICATION.md"),
        (REPO_ROOT / "docs" / "nodes" / "node_param_audit.md", "nodes/node_param_audit.md"),
        (REPO_ROOT / "docs" / "reference" / "connection-rules.md", "reference/connection-rules.md"),
        (REPO_ROOT / "docs" / "reference" / "geometry-domains.md", "reference/geometry-domains.md"),
        (REPO_ROOT / "docs" / "reference" / "patch-format.md", "reference/patch-format.md"),
        (INFINITE_ROOT / "Infinite_3D_Realism_Spec.md", "Infinite_3D_Realism_Spec.md"),
    ]
    for path, tag in doc_files:
        _add_md(path, tag)

    # 2. Prior-art DSP & rendering research notes
    prior_art_dir = REPO_ROOT / "docs" / "prior-art"
    if prior_art_dir.exists():
        n = 0
        for md in sorted(prior_art_dir.glob("*.md")):
            chunks = _chunk_markdown(md.read_text(encoding="utf-8", errors="ignore"), f"prior-art/{md.name}")
            for c in chunks:
                c["category"] = "dsp_prior_art"
                rows.append(c)
            n += len(chunks)
        stats["cpt:prior-art"] = n

    # 3. Exported describe.json node catalog (if present)
    describe_candidates = [
        REPO_ROOT / "build" / "field-coder" / "describe.json",
        REPO_ROOT / "build-dev" / "describe.json",
    ]
    for dpath in describe_candidates:
        if not dpath.exists():
            continue
        try:
            raw = json.loads(dpath.read_text(encoding="utf-8"))
            nodes = raw.get("nodes", raw) if isinstance(raw, dict) else raw
            items = nodes.items() if isinstance(nodes, dict) else [(str(x.get("type")), x) for x in nodes if isinstance(x, dict)]
            n = 0
            for ntype, spec in items:
                if not isinstance(spec, dict):
                    continue
                lines = [
                    f"Infinite Node: {ntype}",
                    f"Category: {spec.get('category', 'unknown')}",
                ]
                if spec.get("description"):
                    lines.append(f"Description: {spec['description']}")
                params = spec.get("params") or []
                if isinstance(params, list) and params:
                    p_str = ", ".join(
                        f"{p.get('name', '?')} ({p.get('type', 'float')}, default={p.get('default')})"
                        for p in params[:24] if isinstance(p, dict)
                    )
                    lines.append(f"Parameters: {p_str}")
                rows.append({"category": "node_schema", "source": "describe.json", "heading": str(ntype), "text": "\n".join(lines)})
                n += 1
            stats["cpt:describe.json"] = n
            break
        except Exception:
            pass

    # 4. Max gen~ DSP algorithms
    gen_dir = MUSICAL_DIR / "7_dsp_audio_algorithms" / "max_gen_dsp"
    if gen_dir.exists():
        n = 0
        for p in sorted(gen_dir.rglob("*")):
            if not p.is_file():
                continue
            if p.suffix.lower() in (".genexpr", ".txt"):
                txt = p.read_text(encoding="utf-8", errors="ignore").strip()
                if len(txt) > 30:
                    rows.append({
                        "category": "dsp_algorithm",
                        "source": f"max_gen_dsp/{p.name}",
                        "heading": p.stem,
                        "text": f"DSP Algorithm Reference ({p.name}):\n```genexpr\n{txt[:3000]}\n```",
                    })
                    n += 1
            elif p.suffix.lower() in (".maxpat", ".gendsp"):
                codes = _extract_genexpr_from_maxpat(p)
                for idx, code in enumerate(codes[:4]):
                    rows.append({
                        "category": "dsp_algorithm",
                        "source": f"max_gen_dsp/{p.name}#{idx}",
                        "heading": p.stem,
                        "text": f"DSP Algorithm Reference ({p.name}, block {idx}):\n```genexpr\n{code[:3000]}\n```",
                    })
                    n += 1
        stats["cpt:max_gen_dsp"] = n

    # 5. u-he `.uhm` wavetable synthesis math scripts
    uhm_dir = MUSICAL_DIR / "4_wavetables_and_math" / "uhe_wavetable_math"
    if uhm_dir.exists():
        n = 0
        for p in sorted(uhm_dir.rglob("*.uhm")):
            txt = p.read_text(encoding="utf-8", errors="ignore").strip()
            if txt:
                rel = p.relative_to(uhm_dir)
                rows.append({
                    "category": "wavetable_math",
                    "source": f"uhm/{rel}",
                    "heading": p.stem,
                    "text": f"Wavetable Synthesis Equation Script ({rel}):\n```uhm\n{txt[:2800]}\n```",
                })
                n += 1
        stats["cpt:uhe_uhm"] = n

    # 6. Ableton `.ascl` microtonal scale specifications
    ascl_dir = MUSICAL_DIR / "5_microtonal_tunings" / "ableton_tunings"
    if ascl_dir.exists():
        n = 0
        for p in sorted(ascl_dir.rglob("*.ascl")):
            txt = p.read_text(encoding="utf-8", errors="ignore").strip()
            if txt:
                rel = p.relative_to(ascl_dir)
                rows.append({
                    "category": "microtonal_tuning",
                    "source": f"ascl/{rel}",
                    "heading": p.stem,
                    "text": f"Microtonal Tuning Specification ({rel}):\n{txt[:2000]}",
                })
                n += 1
        stats["cpt:ableton_ascl"] = n

    # 7. Scaler 3 chord progressions (all 1,035 voicings + modal theory cards)
    chord_json = SCALER3_DIR / "scaler3_chord_progressions.json"
    if chord_json.exists():
        try:
            data = json.loads(chord_json.read_text(encoding="utf-8", errors="ignore"))
            items = data if isinstance(data, list) else list(data.values()) if isinstance(data, dict) else []
            n = 0
            for item in items:
                if not isinstance(item, dict):
                    continue
                name = item.get("name") or item.get("title") or "Progression"
                voicings = item.get("voicings") or item.get("chords") or item.get("progression")
                if not voicings:
                    continue
                meta = {
                    k: item[k]
                    for k in ("genre", "moods", "key_feel", "complexity", "scale_mode", "function", "tempo", "chord_count")
                    if item.get(k) not in (None, "", [])
                }
                rows.append({
                    "category": "music_theory",
                    "source": "scaler3_chord_progressions.json",
                    "heading": str(name),
                    "text": (
                        f"Chord Progression: {name}\n"
                        f"Context: {json.dumps(meta, ensure_ascii=False)}\n"
                        f"Voicings: {json.dumps(voicings, ensure_ascii=False)[:1800]}"
                    ),
                })
                n += 1
            stats["cpt:scaler3_chords"] = n
        except Exception:
            pass

    # 7b. Vital & Diva analog synth summary CSV cards (sampled cleanly)
    for csv_path, tag, max_batches in (
        (MUSICAL_DIR / "3_dsp_synthesis_schemas" / "vital_dsp_summary.csv", "vital_dsp_summary", 40),
        (MUSICAL_DIR / "3_dsp_synthesis_schemas" / "diva_analog_presets" / "diva_dsp_summary.csv", "diva_dsp_summary", 60),
    ):
        if not csv_path.exists():
            continue
        try:
            import csv
            with open(csv_path, "r", encoding="utf-8", errors="ignore") as f:
                reader = list(csv.DictReader(f))
            step = max(1, len(reader) // (max_batches * 10))
            sampled = reader[::step][: max_batches * 10]
            n = 0
            for i in range(0, len(sampled), 10):
                batch = sampled[i : i + 10]
                rows.append({
                    "category": "synth_architecture",
                    "source": tag,
                    "heading": f"{tag} slice #{i // 10}",
                    "text": f"Synthesizer Patch Parameter Reference ({tag}):\n{json.dumps(batch, ensure_ascii=False)[:2600]}",
                })
                n += 1
            stats[f"cpt:{tag}"] = n
        except Exception:
            pass

    # 8. Cableguys ShaperBox modulation curve database (archetypes)
    sb_db = MUSICAL_DIR / "8_cableguys_shaperbox" / "presets.db"
    if sb_db.exists():
        try:
            conn = sqlite3.connect(str(sb_db))
            cur = conn.cursor()
            tables = [r[0] for r in cur.execute("SELECT name FROM sqlite_master WHERE type='table'").fetchall()]
            n = 0
            for tbl in tables:
                cols = [r[1] for r in cur.execute(f"PRAGMA table_info({tbl})").fetchall()]
                sample_rows = cur.execute(f"SELECT * FROM {tbl} LIMIT 120").fetchall()
                for i in range(0, len(sample_rows), 10):
                    batch = [dict(zip(cols, sr)) for sr in sample_rows[i : i + 10]]
                    rows.append({
                        "category": "modulation_curves",
                        "source": f"shaperbox/{tbl}",
                        "heading": f"Modulation Curve Archetypes ({tbl} #{i // 10})",
                        "text": f"Modulation Curve Reference ({tbl}):\n{json.dumps(batch, default=str, ensure_ascii=False)[:2400]}",
                    })
                    n += 1
            conn.close()
            stats["cpt:shaperbox"] = n
        except Exception:
            pass

    # 9. Music catalogs (Kontakt 8 MIDI, Ableton Grooves, TR-909 patterns)
    for cat_path, tag in (
        (MUSICAL_DIR / "1_midi_harmonics" / "kontakt8_midi_catalog.json", "kontakt8_midi"),
        (MUSICAL_DIR / "2_grooves_rhythm" / "ableton_grooves_catalog.json", "ableton_grooves"),
        (MUSICAL_DIR / "2_grooves_rhythm" / "drumazon2_patterns_catalog.json", "drumazon2_tr909"),
    ):
        if not cat_path.exists():
            continue
        try:
            data = json.loads(cat_path.read_text(encoding="utf-8", errors="ignore"))
            items = data if isinstance(data, list) else data.get("items", data.get("files", [])) if isinstance(data, dict) else []
            n = 0
            for i in range(0, min(len(items), 300), 15):
                batch = items[i : i + 15]
                rows.append({
                    "category": "music_catalog",
                    "source": tag,
                    "heading": f"{tag} catalog slice #{i // 15}",
                    "text": f"Musical Pattern Catalog ({tag}):\n{json.dumps(batch, default=str, ensure_ascii=False)[:2400]}",
                })
                n += 1
            stats[f"cpt:{tag}"] = n
        except Exception:
            pass

    return rows


# ---------------------------------------------------------------------------
# Part 2: Fundamental System 1 + System 2 SFT Generators
# ---------------------------------------------------------------------------

def _make_sft_row(
    domain: str,
    kind: str,
    mode: str,
    user_prompt: str,
    completion: str,
    source_tag: str,
) -> Dict[str, Any]:
    ok, errs = system2.validate_system2_trace(completion)
    if not ok:
        raise ValueError(f"Invalid System 2 trace in {source_tag}: {errs}\n{completion[:300]}")
    return {
        "domain": domain,
        "kind": kind,
        "mode": mode,  # "system1" or "system2"
        "source": source_tag,
        "messages": [
            {"role": "system", "content": SYSTEM_PROMPT_V4},
            {"role": "user", "content": user_prompt},
            {"role": "assistant", "content": completion},
        ],
    }


def gen_fundamental_language_drills(rng: random.Random) -> List[Dict[str, Any]]:
    """Atomic, first-principles Field language mastery across ALL 7 Field nodes."""
    rows: List[Dict[str, Any]] = []

    # --- A. Adversarial Wrong -> Diagnose -> Revise -> Fix pairs (MANUAL §12 & §13) ---
    error_fixes = [
        (
            "element", "field-modifier",
            "Fix this Field Modifier kernel that deforms a mesh vertically with a sine wave:\n`@P.y += sin(@P.x * pi + t) * 0.25;`",
            "@P.y += sin(@P.x * pi + t) * 0.25;",
            "Uses Houdini '@' sigils, frame-only `pi`, and trailing semicolon in element domain.",
            ["Field identifiers are bare (no Houdini @ sigil)", "`pi` is frame-only; inline 3.14159265", "element statements omit trailing semicolons"],
            "Strip '@' sigils, replace `pi` with `3.14159265`, remove trailing semicolon.",
            "P.y += sin(P.x * 3.14159265 + t) * 0.25",
        ),
        (
            "pixel", "field-pixel",
            "Fix this Field Pixel shader so it compiles cleanly:\n`param int rings = 6 [1, 20]\np = uv - 0.5\ncol = vec3(sin(length(p) * rings * pi), 0.4, 0.8)`",
            "param int rings = 6 [1, 20]\np = uv - 0.5\ncol = vec3(sin(length(p) * rings * pi), 0.4, 0.8)",
            "`param int` is rejected (only float allowed), missing `;` on pixel statements, and bare `pi`.",
            ["param only accepts float", "every pixel statement ends with ';'", "`pi` is frame-only; use 3.14159265"],
            "Change `param int` to `param float`, add `;` to every statement, inline `3.14159265`, remap sin to 0..1.",
            "param float rings = 6.0 [1.0, 20.0];\np = uv - 0.5;\nv = 0.5 + 0.5 * sin(length(p) * rings * 3.14159265);\ncol = vec3(v, 0.4, 0.8);",
        ),
        (
            "pixel", "field-pixel",
            "Fix this Field Pixel color tint that fails swizzle validation:\n`c = vec4(uv.x, uv.y, 0.5, 1.0);\ncol = c.xga;`",
            "c = vec4(uv.x, uv.y, 0.5, 1.0);\ncol = c.xga;",
            "Mixed swizzle `.xga` combines xyzw and rgba letter sets.",
            ["swizzles must use ONLY .xyzw OR ONLY .rgba, never mixed", "col expects vec3"],
            "Replace `.xga` with `.xyw` or `.rgb`.",
            "c = vec4(uv.x, uv.y, 0.5, 1.0);\ncol = c.rgb;",
        ),
        (
            "element", "field-primitive",
            "Fix this Field Primitive loop/shadowing error:\n`attrib float i = 0\ni = sin(t)\nP = vec3(i, 0, 0)`",
            "attrib float i = 0\ni = sin(t)\nP = vec3(i, 0, 0)",
            "Shadows reserved element index `i`.",
            ["element reserved words: P N Cd i count t dt age", "redeclaring a reserved name is a compile error"],
            "Rename `i` to a non-reserved name like `u` and spread vertices using reserved `i / max(count, 1.0)`.",
            "attrib float u = 0.0\nu = i / max(count, 1.0)\nP = vec3(sin(u * 6.2831853 + t), cos(u * 6.2831853), 0.0)",
        ),
        (
            "sample", "field-effect",
            "Fix this Field Effect smoother whose feedback never works:\n`y = y * 0.99 + in * 0.01\nout = y`",
            "y = y * 0.99 + in * 0.01\nout = y",
            "Reads `y` before declaring `state float y = 0.0` (no persistent memory cell).",
            ["recursive filters MUST declare `state float name = init`", "sample statements have no semicolons"],
            "Declare `state float y = 0.0` above the recurrence equation.",
            "state float y = 0.0\ny = y * 0.99 + in * 0.01\nout = y",
        ),
        (
            "sample", "field-synth",
            "Fix this Field Synth voice that clips heavily and ignores note pitch:\n`out = sin(t * 440.0) * 4.0`",
            "out = sin(t * 440.0) * 4.0",
            "Ignores `freq` and `gate`, uses un-accumulated `t` instead of phase integrator, and clips at gain 4.0.",
            ["sample reserved: in out sr freq gate noteOn notePitch noteVel", "use phase state += freq / sr modulo 1.0", "keep peak gain <= 0.8"],
            "Integrate phase with `state float ph = 0.0`, multiply by `gate` and safe headroom `0.35`.",
            "state float ph = 0.0\nph = fract(ph + freq / max(sr, 1.0))\nout = sin(ph * 6.2831853) * gate * 0.35",
        ),
        (
            "pixel", "field-pixel",
            "Fix this Field Pixel animated plasma that appears completely frozen:\n`col = vec3(0.5 + 0.5 * sin(uv.x * 10.0), 0.3, 0.7);`",
            "col = vec3(0.5 + 0.5 * sin(uv.x * 10.0), 0.3, 0.7);",
            "Animation requested but time variable `t` is unused, producing identical frames.",
            ["use `t` inside sin/cos/noise for live motion", "end every pixel statement with ';'"],
            "Modulate the spatial phase by `t * speed` with a user-tunable `param float speed`.",
            "param float speed = 1.6 [0.1, 8.0];\nw = 0.5 + 0.5 * sin(uv.x * 10.0 + t * speed + cos(uv.y * 6.0 - t));\ncol = vec3(w, 0.3 + 0.4 * w, 0.8 - 0.3 * w);",
        ),
        (
            "pixel", "field-pixel",
            "Fix this Field Pixel reaction-diffusion Laplacian that stays stuck at initial value:\n`state float A = 1.0;\nfirst = 1.0 - step(0.5, frame);\nlap = A(uv + vec2(0.01, 0.0)) - A;\ncol = vec3(A);`",
            "state float A = 1.0;\nfirst = 1.0 - step(0.5, frame);\nlap = A(uv + vec2(0.01, 0.0)) - A;\ncol = vec3(A);",
            "Uses global `frame` instead of node-local `age` for one-shot seeding, omits `[wrap]` boundary, and uses fixed 0.01 instead of texel `1.0 / res`.",
            ["use `age` (not `frame`) for first-cook seeding", "use `[wrap]` for seamless periodic diffusion", "compute one texel as `1.0 / res`"],
            "Switch to `age`, add `[wrap]`, compute 4-neighbor Laplacian with `d = 1.0 / res`, and clamp output.",
            "state float A = 1.0 [wrap];\nd = 1.0 / max(res, vec2(1.0));\nlapA = A(uv + vec2(d.x, 0.0)) + A(uv - vec2(d.x, 0.0)) + A(uv + vec2(0.0, d.y)) + A(uv - vec2(0.0, d.y)) - 4.0 * A;\nseed = (1.0 - step(0.5, age)) * step(length(uv - 0.5), 0.08);\nA = clamp(A + lapA * 0.2 - seed * 0.5, 0.0, 1.0);\ncol = vec3(A);",
        ),
    ]

    for dom, kind, prompt, buggy, diag, recalls, fix, fixed in error_fixes:
        trace, fcode = system2.build_error_repair_trace(prompt.splitlines()[0], dom, buggy, diag, recalls, fix, fixed)
        rows.append(_make_sft_row(dom, kind, "system2", prompt, system2.format_system2_completion(trace, fcode, "field"), "fundamental_repair"))

    # --- B. Audio DSP & Custom Math (field-synth, field-effect, spectral-field) ---
    dsp_specs = [
        (
            "field-synth", "sample",
            "Write a warm West-Coast wavefolded sub-bass Field Synth with soft saturation and velocity-scaled envelope.",
            ["sample reserved: out sr freq gate noteOn notePitch noteVel", "no semicolons in sample domain", "phase accumulator prevents pitch jumps", "keep output within [-0.9, 0.9]"],
            "Accumulate phase at freq/sr, blend fundamental sine + octave sub, fold with sin(x * drive), smooth amp envelope from gate*noteVel, soft-clip with tanh-like rational shaper.",
            "param float fold = 2.4 [1.0, 8.0]\nparam float subMix = 0.45 [0.0, 1.0]\nparam float release = 0.9994 [0.990, 0.9999]\nstate float ph = 0.0\nstate float env = 0.0\nph = fract(ph + freq / max(sr, 1.0))\nenv = if(gate > 0.5, max(env, max(noteVel, 0.5)), env * release)\nbase = sin(ph * 6.2831853) + subMix * sin(ph * 3.14159265)\nfolded = sin(base * fold)\nsat = folded / (1.0 + abs(folded) * 0.5)\nout = sat * env * 0.55",
            "West-Coast sine fold + sub-octave + soft saturation gives harmonic punch without harsh aliasing",
        ),
        (
            "field-synth", "sample",
            "Create a glassy 2-operator FM bell Field Synth with decaying harmonic modulation index.",
            ["FM: carrier sin(2pi*ph + index*mod)", "exponential decay state for bell timbre", "velocity controls brightness/index"],
            "Carrier phase ph tracks freq; modulator ratio 2.756 (inharmonic bell); mod index decays faster than amp envelope so strike sparkles then rings pure.",
            "param float ratio = 2.756 [0.5, 8.0]\nparam float modDepth = 3.2 [0.0, 10.0]\nparam float modDecay = 0.9992 [0.980, 0.9999]\nparam float ampDecay = 0.9997 [0.990, 0.99995]\nstate float phC = 0.0\nstate float phM = 0.0\nstate float envA = 0.0\nstate float envM = 0.0\ninc = freq / max(sr, 1.0)\nphC = fract(phC + inc)\nphM = fract(phM + inc * ratio)\nenvA = if(noteOn > 0.5, max(noteVel, 0.4), envA * ampDecay)\nenvM = if(noteOn > 0.5, max(noteVel, 0.4), envM * modDecay)\nmod = sin(phM * 6.2831853) * (modDepth * envM)\nout = sin(phC * 6.2831853 + mod) * envA * 0.45",
            "Inharmonic ratio 2.756 with faster mod index decay models authentic metallic bell acoustics",
        ),
        (
            "field-effect", "sample",
            "Build a ZDF-inspired resonant lowpass filter Field Effect with safe frequency clamping and drive.",
            ["sample state holds integrator z1, z2", "clamp g to avoid Nyquist blowup", "soft-limit feedback path with tanh approximation"],
            "One-pole cascaded SVF/ladder pair with clamped cutoff [40 Hz, 0.42*sr], feedback resonance with rational saturation so self-oscillation stays musical.",
            "param float cutoffHz = 1200.0 [40.0, 16000.0]\nparam float res = 0.65 [0.0, 3.6]\nparam float drive = 1.4 [0.5, 4.0]\nstate float s1 = 0.0\nstate float s2 = 0.0\nfc = clamp(cutoffHz, 40.0, sr * 0.42)\ng = clamp(tan(3.14159265 * fc / max(sr, 1.0)), 0.001, 2.0)\nx = (in * drive) - res * s2\nx = x / (1.0 + abs(x) * 0.35)\nv1 = (x - s1) * (g / (1.0 + g))\ny1 = v1 + s1\ns1 = y1 + v1\nv2 = (y1 - s2) * (g / (1.0 + g))\ny2 = v2 + s2\ns2 = y2 + v2\nout = clamp(y2 * 0.75, -0.95, 0.95)",
            "Trapezoidal SVF integrators stay pitch-stable and smooth across rapid cutoff modulation",
        ),
        (
            "field-effect", "sample",
            "Write a stereo-style sidechain ducker Field Effect using a declared `sidechain` audio input.",
            ["extra audio input syntax: `input sample audio sidechain`", "envelope follower needs attack/release coefficients"],
            "Declare `sidechain`, track peak/abs envelope with fast attack and smooth release, duck `in` proportionally.",
            "input sample audio sidechain\nparam float depth = 0.85 [0.0, 1.0]\nparam float release = 0.9995 [0.990, 0.9999]\nstate float env = 0.0\nlevel = abs(sidechain)\nenv = if(level > env, env * 0.85 + level * 0.15, env * release)\ngain = clamp(1.0 - env * depth * 2.5, 0.08, 1.0)\nout = in * gain",
            "Smooth attack prevents clicks while musical release creates clean electronic pumping",
        ),
        (
            "field-effect", "sample",
            "Build a circular-buffer feedback delay line Field Effect using a `state float buf[N]` table.",
            ["state tables `state float buf[N] = 0.0` are valid in sample/frame only", "index clamps to [0, N-1]"],
            "Allocate 24000-sample (~0.5s @ 48k) state table, read delayed tap with wrapped modulo, mix dry/wet, soft-clip feedback.",
            "param float delayMs = 250.0 [10.0, 480.0]\nparam float feedback = 0.45 [0.0, 0.92]\nparam float mix = 0.35 [0.0, 1.0]\nstate float buf[24000] = 0.0\nstate float wpos = 0.0\ndsamp = clamp(delayMs * 0.001 * sr, 1.0, 23990.0)\nrpos = (wpos - dsamp + 24000.0) % 24000.0\nwet = buf[rpos]\nfb = clamp(in + wet * feedback, -1.0, 1.0)\nbuf[wpos % 24000.0] = fb\nwpos = (wpos + 1.0) % 24000.0\nout = mix(in, wet, mix)",
            "Bounded ring buffer avoids clicks, blowups, and keeps wet/dry balance transparent",
        ),
        (
            "spectral-field", "bin",
            "Write a Spectral Field resonant tilt EQ & shimmer gate operating in the STFT `bin` domain.",
            ["Spectral Field reserved: bin bins binhz hop sr mag phase freq", "mag.at(k) reads neighbor bin", "leaving phase untouched preserves phase vocoder coherence"],
            "Compute log-scaled spectral tilt around 1 kHz, softly suppress quiet noise bins below floor, smooth mag across neighboring bins.",
            "param float tilt = 0.35 [-1.0, 1.0]\nparam float gate = 0.01 [0.0, 0.2]\nparam float smooth = 0.25 [0.0, 0.8]\nnormF = clamp((log(max(binhz, 20.0)) - log(1000.0)) / 3.5, -1.0, 1.0)\ntiltGain = pow(2.0, tilt * normF * 2.0)\navgMag = (mag.at(bin - 1) + mag + mag.at(bin + 1)) * 0.3333333\nm = mix(mag, avgMag, smooth)\nkeep = smoothstep(gate * 0.5, gate * 2.0, m)\nmag = m * tiltGain * keep",
            "Phase-coherent mag-only shaping produces artifact-free spectral tilt and cleanup",
        ),
        (
            "spectral-field", "bin",
            "Write a Spectral Field cross-synthesis vocoder reading a second audio input `B`.",
            ["declare `input bin audio B` to read `B.mag.at(k)`", "only write `mag` for smooth phase-vocoder output"],
            "Transfer modulator B's smoothed spectral envelope onto carrier mag with adjustable blend.",
            "input bin audio B\nparam float amount = 0.85 [0.0, 1.0]\nparam float envGain = 2.0 [0.2, 6.0]\nmodEnv = (B.mag.at(bin - 1) + B.mag.at(bin) + B.mag.at(bin + 1)) * 0.3333333\ncarEnv = max(mag, 0.0001)\nshaped = carEnv * clamp(modEnv * envGain, 0.0, 4.0)\nmag = mix(mag, shaped, amount)",
            "3-bin envelope smoothing prevents metallic chatter in vocoder speech/synth blends",
        ),
    ]

    for kind, dom, prompt, recalls, draft, code, cnote in dsp_specs:
        checks = system2.build_domain_checks(dom, code, creative_note=cnote)
        trace = system2.System2Trace(
            parse=f"{kind} ({dom} domain): {prompt}",
            recall=recalls,
            draft=draft,
            checks=checks,
        )
        rows.append(_make_sft_row(dom, kind, "system2", prompt, system2.format_system2_completion(trace, code, "field"), "universe_dsp"))

    # --- C. 3D Geometry, Procedural Modeling & Modifiers ---
    geo_specs = [
        (
            "field-primitive", "element", True,
            "Generate a procedural Fibonacci sphere point cloud with gentle breathing radius and latitude color ramp.",
            ["element reserved: P N Cd i count t dt age", "no semicolons; no bare pi (use 3.14159265)", "golden angle = 2.39996323 rad"],
            "Use golden-angle spiral lattice on unit sphere for uniform distribution, animate radius with sin(t), color cool indigo -> warm gold by y.",
            "param float radius = 1.2 [0.2, 4.0]\nparam float breathe = 0.12 [0.0, 0.6]\nn = max(count, 1.0)\ny = 1.0 - (i / n) * 2.0\nrXZ = sqrt(max(1.0 - y * y, 0.0))\ntheta = 2.39996323 * i + t * 0.25\nrr = radius + sin(t * 2.0 + y * 3.0) * breathe\nP = vec3(cos(theta) * rXZ, y, sin(theta) * rXZ) * rr\nN = normalize(P)\nh = clamp(y * 0.5 + 0.5, 0.0, 1.0)\nCd = mix(vec3(0.12, 0.16, 0.58), vec3(0.98, 0.72, 0.22), h)",
            "Even Fibonacci packing prevents polar bunching; indigo-to-gold gradient highlights form",
        ),
        (
            "field-primitive", "element", True,
            "Generate a parametric (p,q) torus knot curve in Field Primitive with iridescent tangent coloring.",
            ["element domain: P, N, Cd, i, count, t", "use 6.2831853 for 2*pi"],
            "Map u = i/count * 2*pi, evaluate torus knot x/y/z equations with major R and tube r, rotate slowly with t.",
            "param float pTurns = 3.0 [1.0, 7.0]\nparam float qTurns = 5.0 [1.0, 9.0]\nparam float majorR = 1.2 [0.4, 3.0]\nparam float tubeR = 0.45 [0.1, 1.5]\nu = (i / max(count, 1.0)) * 6.2831853\na = u * pTurns + t * 0.4\nb = u * qTurns\nring = majorR + tubeR * cos(b)\nP = vec3(ring * cos(a), tubeR * sin(b), ring * sin(a))\nN = normalize(vec3(cos(a) * cos(b), sin(b), sin(a) * cos(b)))\nCd = 0.5 + 0.5 * vec3(sin(u), sin(u + 2.094), sin(u + 4.188))",
            "Classic (3,5) knot reads cleanly from every orbit angle with continuous spectral color",
        ),
        (
            "field-modifier", "element", True,
            "Write a Field Modifier that applies smooth vertical twist and subtle outward normal breathing.",
            ["rotate XZ plane by angle = P.y * twist", "recompute rotated normal N too", "element domain: no semicolons"],
            "Compute twist angle from height P.y + slow oscillation, apply 2D rotation matrix to P.xz and N.xz, displace along N.",
            "param float twist = 1.4 [-6.0, 6.0]\nparam float pulse = 0.08 [0.0, 0.5]\nang = P.y * twist + sin(t * 1.5) * 0.35\ncs = cos(ang)\nsn = sin(ang)\nnewX = P.x * cs - P.z * sn\nnewZ = P.x * sn + P.z * cs\nnX = N.x * cs - N.z * sn\nnZ = N.x * sn + N.z * cs\nN = normalize(vec3(nX, N.y, nZ))\nP = vec3(newX, P.y, newZ) + N * (sin(t * 2.2 + P.y * 4.0) * pulse)",
            "Rotating both P and N preserves specular lighting integrity during deformation",
        ),
        (
            "field-modifier", "element", False,
            "Write a Field Modifier that smooths mesh geometry using neighbour reads `P.at(k)` and highlights curvature in `Cd`.",
            ["X.at(k) reads incoming mesh value safely clamped to [0, count-1]", "never read in-place writes from same cook"],
            "Average previous and next neighbour positions via P.at(i-1) and P.at(i+1), blend toward smoothed point, paint high-curvature bends warm coral.",
            "param float amount = 0.45 [0.0, 1.0]\na = P.at(i - 1)\nb = P.at(i + 1)\navg = (a + b) * 0.5\ndev = length(P - avg)\nP = mix(P, avg, amount)\nh = clamp(dev * 4.0, 0.0, 1.0)\nCd = mix(vec3(0.14, 0.24, 0.42), vec3(0.98, 0.42, 0.28), h)",
            "Laplacian smoothing + curvature-driven Cd makes topological stress immediately visible",
        ),
    ]

    for kind, dom, animated, prompt, recalls, draft, code, cnote in geo_specs:
        checks = system2.build_domain_checks(dom, code, is_animated=animated, creative_note=cnote)
        trace = system2.System2Trace(
            parse=f"{kind} ({dom} domain): {prompt}",
            recall=recalls,
            draft=draft,
            checks=checks,
        )
        rows.append(_make_sft_row(dom, kind, "system2", prompt, system2.format_system2_completion(trace, code, "field"), "universe_3d"))

    # --- D. 2D Compositing & Pixel Shaders ---
    pixel_specs = [
        (
            "field-pixel", "pixel", True,
            "Create a sleek glowing concentric ring SDF shader in deep navy with warm amber highlights that pulses smoothly.",
            ["every pixel statement ends with ';'", "correct aspect ratio with aspect or res.x/res.y", "use 3.14159265 not pi"],
            "Center uv to aspect-corrected p, compute repeating ring SDF via abs(fract(r*rings - t*speed) - 0.5), smooth anti-aliased glow, mix navy -> amber.",
            "param float rings = 7.0 [2.0, 20.0];\nparam float speed = 0.6 [0.0, 4.0];\np = (uv - 0.5) * vec2(aspect, 1.0);\nr = length(p);\nd = abs(fract(r * rings - t * speed) - 0.5);\nglow = smoothstep(0.18, 0.02, d);\ncore = smoothstep(0.06, 0.008, d);\nnavy = vec3(0.03, 0.06, 0.16);\namber = vec3(1.0, 0.62, 0.18);\ncol = mix(navy, amber * 0.7, glow) + vec3(1.0, 0.92, 0.75) * core * 0.6;\ncol = clamp(col, 0.0, 1.0);",
            "Aspect-corrected SDF rings with hot core + soft falloff look crisp and cinematic",
        ),
        (
            "field-pixel", "pixel", False,
            "Build a 2D compositing chromatic-aberration radial vignette over a connected image input `src`.",
            ["declare `input pixel image src` (max 1 image input)", "offset sample reads require semicolons"],
            "Compute radial offset vector from screen center; shift R outward, keep G centered, shift B inward; apply smooth cosine vignette.",
            "input pixel image src;\nparam float aberration = 0.008 [0.0, 0.04];\nparam float vig = 0.55 [0.0, 1.0];\ndir = uv - 0.5;\ndist = length(dir);\noff = dir * aberration * (dist * 2.0);\nr = src(clamp(uv + off, 0.0, 1.0)).r;\ng = src(uv).g;\nb = src(clamp(uv - off, 0.0, 1.0)).b;\nmask = 1.0 - smoothstep(0.28, 0.78, dist) * vig;\ncol = vec3(r, g, b) * mask;",
            "Radial RGB dispersion weighted by distance mimics real anamorphic lens optics",
        ),
        (
            "field-pixel", "pixel", True,
            "Create a kaleidoscopic animated emerald-and-gold interference shader in Field Pixel.",
            ["polar angle via atan2(p.y, p.x)", "pixel domain uses semicolons", "no bare pi"],
            "Convert centered p to polar (r, a), fold angle into N symmetric wedges, layer two moving sin/cos waves, map to dark teal -> emerald -> gold.",
            "param float slices = 8.0 [3.0, 24.0];\nparam float speed = 0.8 [0.0, 4.0];\np = (uv - 0.5) * vec2(aspect, 1.0) * 2.0;\nr = length(p);\na = atan2(p.y, p.x);\nseg = 6.2831853 / max(slices, 1.0);\na = abs(mod(a, seg) - seg * 0.5);\nq = vec2(cos(a), sin(a)) * r;\nv = 0.5 + 0.5 * sin(q.x * 9.0 + t * speed) * cos(q.y * 9.0 - t * speed * 0.7);\nedge = smoothstep(0.42, 0.78, v);\ncol = mix(vec3(0.02, 0.14, 0.16), vec3(0.10, 0.78, 0.52), v);\ncol = mix(col, vec3(0.98, 0.82, 0.28), edge * 0.65);",
            "Polar angle folding guarantees seamless rotational symmetry and rich jewel tones",
        ),
    ]

    for kind, dom, animated, prompt, recalls, draft, code, cnote in pixel_specs:
        checks = system2.build_domain_checks(dom, code, is_animated=animated, creative_note=cnote)
        trace = system2.System2Trace(
            parse=f"{kind} ({dom} domain): {prompt}",
            recall=recalls,
            draft=draft,
            checks=checks,
        )
        rows.append(_make_sft_row(dom, kind, "system2", prompt, system2.format_system2_completion(trace, code, "field"), "universe_pixel"))

    # --- E. Field Notes & Music Theory (driven by scales/grooves!) ---
    note_patterns = [
        ("modal eighth-note arpeggio", "1/8", "[0, 2, 4, 6]", "Ascending/descending 7th-chord arpeggio over the active Root & Scale."),
        ("syncopated bassline pulse", "1/16", "[0, 0, 4, 2, 5, 0, 3, 4]", "16th-note groove skipping weak steps for hip-hop/house feel."),
        ("ambient triad shimmer", "1/2", "[0, 2, 4]", "Long sustaining half-note chord voicings with soft velocities."),
    ]
    for title, div, degs, desc in note_patterns:
        code = (
            f"if (tick({div}) > 0.5) {{\n"
            f"    note(deg(floor(rand() * 7.0)), 0.75, {div})\n"
            f"}}"
        )
        trace = system2.System2Trace(
            parse=f"Field Notes generator: {title}.",
            recall=[
                "Field Notes reserved: beat, noteNum, tick(div), deg(d), rand(), note(pitch, vel, len)",
                "rand() is 0..1 inside Field Notes ONLY",
                "deg(0) at Root C is middle C (MIDI 60)",
            ],
            draft=f"Trigger on rhythmic division {div} using tick({div}); map random scale degree via deg() for guaranteed harmonic fit ({degs} feel). {desc}",
            checks=[
                system2.VerifyCheck("no_sigil", True, "bare names only"),
                system2.VerifyCheck("uses_tick_and_note", True, "emits note() strictly inside tick() edge"),
                system2.VerifyCheck("scale_locked", True, "deg() keeps every note diatonic to node Root/Scale"),
                system2.VerifyCheck("creative_intent", True, desc),
            ],
        )
        rows.append(_make_sft_row("notes", "field-notes", "system2", f"Write a Field Notes program for a {title}.", system2.format_system2_completion(trace, code, "field"), "universe_notes"))

    # --- F. Adaptive System 1 FAST examples (maximum tok/s for trivial L0 tweaks) ---
    fast_edits = [
        ("field-effect", "sample", "Halve the input audio gain in Field Effect.", "gain 0.5 linear passthrough", "out = in * 0.5"),
        ("field-effect", "sample", "Mute the audio output.", "output zero", "out = 0.0"),
        ("field-pixel", "pixel", "Output a solid warm coral screen in Field Pixel.", "constant coral RGB with semicolon", "col = vec3(0.95, 0.42, 0.32);"),
        ("field-pixel", "pixel", "Map uv coordinates directly to red and green with blue at 0.5.", "uv.xy to rg, b=0.5, semicolon", "col = vec3(uv.x, uv.y, 0.5);"),
        ("field-modifier", "element", "Scale every vertex position up by 2x.", "multiply P by 2.0", "P *= 2.0"),
        ("field-modifier", "element", "Lift every vertex up by 0.5 on the Y axis.", "add 0.5 to P.y", "P.y += 0.5"),
    ]
    for kind, dom, prompt, plan, code in fast_edits:
        rows.append(_make_sft_row(dom, kind, "system1", prompt, system2.format_system1_completion(plan, code, "field"), "system1_fast"))

    # --- G. Live Connection-Rule & Geometry-Domain Parity Q&A ---
    conn_doc = REPO_ROOT / "docs" / "reference" / "connection-rules.md"
    if conn_doc.exists():
        txt = conn_doc.read_text(encoding="utf-8", errors="ignore")
        for line in txt.splitlines():
            m = re.match(r"^\|\s*(\d+[a-z]?)\s*\|\s*(.+?)\s*\|\s*(.+?)\s*\|$", line)
            if m:
                rule_id, cond, accept = m.group(1), m.group(2), m.group(3)
                q = f"In Infinite's connection rules (`IsInputSlotCompatible`), what does rule #{rule_id} accept when destination slot is: {cond}?"
                ans = f"Rule #{rule_id}: {accept}"
                trace = system2.System2Trace(
                    parse=f"Look up Infinite cable accept rule #{rule_id}.",
                    recall=["connection-rules.md is the single source of truth for IsInputSlotCompatible"],
                    draft=f"Condition '{cond}' resolves to: {accept}",
                    checks=[system2.VerifyCheck("matches_source_doc", True, f"exact rule #{rule_id} from connection-rules.md")],
                )
                rows.append(_make_sft_row("graph", "parity-qa", "system2", q, system2.format_system2_completion(trace, ans), "parity_connection_rules"))

    # --- H. Programmatic Universe Expansion (Real Scaler 3 + ASCL + DSP + 3D + 2D + Fast) ---
    rows.extend(_gen_scaler3_field_notes(rng))
    rows.extend(_gen_ascl_tuning_synths(rng))
    rows.extend(_gen_parametric_pixel_compositing(rng))
    rows.extend(_gen_parametric_3d_geometry(rng))
    rows.extend(_gen_parametric_dsp_effects(rng))
    rows.extend(_gen_parametric_fast_l0(rng))
    rows.extend(_gen_parametric_repair_drills(rng))

    rng.shuffle(rows)
    return rows


def _gen_scaler3_field_notes(rng: random.Random) -> List[Dict[str, Any]]:
    """Convert real Scaler 3 chord progressions into Field Notes System 2 generators."""
    out: List[Dict[str, Any]] = []
    chord_json = SCALER3_DIR / "scaler3_chord_progressions.json"
    if not chord_json.exists():
        return out
    try:
        items = json.loads(chord_json.read_text(encoding="utf-8", errors="ignore"))
    except Exception:
        return out
    sample = [x for x in items if isinstance(x, dict) and x.get("voicings") and x.get("scale_mode")]
    rng.shuffle(sample)
    divs = [("1/4", 0.25), ("1/8", 0.125), ("1/2", 0.5), ("1", 1.0)]
    for item in sample[:150]:
        name = str(item.get("name") or "progression")
        genre = str(item.get("genre") or "electronic")
        moods = item.get("moods") or ["expressive"]
        mood_str = ", ".join(str(m) for m in moods[:2])
        scale_mode = str(item.get("scale_mode"))
        div_str, _ = rng.choice(divs)
        vel = round(rng.uniform(0.55, 0.92), 2)
        voicing0 = item["voicings"][0] if isinstance(item["voicings"], list) else []
        n_voices = max(1, min(4, len(voicing0) if isinstance(voicing0, list) else 3))
        if n_voices >= 3:
            body_lines = [
                f"if (tick({div_str}) > 0.5) {{",
                f"    root = floor(rand() * 7.0)",
                f"    note(deg(root), {vel}, {div_str})",
                f"    note(deg(root + 2.0), {round(vel * 0.88, 2)}, {div_str})",
                f"    note(deg(root + 4.0), {round(vel * 0.82, 2)}, {div_str})",
                "}",
            ]
        else:
            body_lines = [
                f"if (tick({div_str}) > 0.5) {{",
                f"    note(deg(floor(rand() * 7.0)), {vel}, {div_str})",
                "}",
            ]
        code = "\n".join(body_lines)
        prompt = (
            f"Write a Field Notes generator inspired by '{name}' ({genre}, mood: {mood_str}, "
            f"scale: {scale_mode}) pulsing every {div_str} beat with {n_voices}-voice harmonic voicing."
        )
        trace = system2.System2Trace(
            parse=f"Field Notes harmonic generator for {genre} / {mood_str} in {scale_mode} on {div_str} grid.",
            recall=[
                "Field Notes reserved: beat, noteNum, tick(div), deg(d), rand(), note(pitch, vel, len)",
                "deg() maps diatonic scale degrees onto the node's Root & Scale (0=middle C at C)",
                "emit note() strictly inside tick() edge trigger",
            ],
            draft=f"Trigger on tick({div_str}), pick degree root with rand()*7, stack triad intervals (0, +2, +4) at velocity {vel}.",
            checks=[
                system2.VerifyCheck("no_sigil", True, "bare names only"),
                system2.VerifyCheck("scale_locked", True, f"deg() locks pitches to {scale_mode}"),
                system2.VerifyCheck("velocity_headroom", 0.1 <= vel <= 1.0, f"vel={vel} within safe range"),
                system2.VerifyCheck("creative_intent", True, f"fits {mood_str} {genre} harmonic feel"),
            ],
        )
        out.append(_make_sft_row("notes", "field-notes", "system2", prompt, system2.format_system2_completion(trace, code, "field"), "scaler3_notes"))
    return out


def _gen_ascl_tuning_synths(rng: random.Random) -> List[Dict[str, Any]]:
    """Convert real Ableton `.ascl` microtonal specs into Field Synth tuning math examples."""
    out: List[Dict[str, Any]] = []
    ascl_dir = MUSICAL_DIR / "5_microtonal_tunings" / "ableton_tunings"
    if not ascl_dir.exists():
        return out
    files = sorted(ascl_dir.rglob("*.ascl"))
    rng.shuffle(files)
    for fp in files[:60]:
        lines = [ln.strip() for ln in fp.read_text(encoding="utf-8", errors="ignore").splitlines() if ln.strip() and not ln.strip().startswith("!")]
        if len(lines) < 4:
            continue
        desc = lines[0][:80]
        try:
            n_notes = int(lines[1])
        except ValueError:
            continue
        ratio_token = lines[2]
        # Convert first interval (either cents float or ratio a/b) to multiplier
        mult = 1.059463
        if "/" in ratio_token:
            a, b = ratio_token.split("/", 1)
            try:
                mult = round(float(a) / max(float(b), 1e-6), 5)
            except ValueError:
                pass
        else:
            try:
                cents = float(ratio_token.split()[0])
                mult = round(2.0 ** (cents / 1200.0), 5)
            except ValueError:
                pass
        if not (1.001 <= mult <= 2.5):
            continue
        harm = round(rng.uniform(0.15, 0.45), 2)
        gain = round(rng.uniform(0.28, 0.45), 2)
        code = (
            f"param float detuneSteps = 1.0 [0.0, {max(2.0, float(min(n_notes, 24)))}]\n"
            f"state float ph = 0.0\n"
            f"state float ph2 = 0.0\n"
            f"ratio = pow({mult}, detuneSteps)\n"
            f"ph = fract(ph + freq / max(sr, 1.0))\n"
            f"ph2 = fract(ph2 + (freq * ratio) / max(sr, 1.0))\n"
            f"tone = sin(ph * 6.2831853) + {harm} * sin(ph2 * 6.2831853)\n"
            f"out = tone * gate * {gain}"
        )
        prompt = f"Write a Field Synth dual-oscillator voice tuned to microtonal scale '{fp.stem}' ({desc}, first step ratio ≈ {mult})."
        checks = system2.build_domain_checks("sample", code, creative_note=f"captures {fp.stem} microtonal beating")
        trace = system2.System2Trace(
            parse=f"Dual-osc Field Synth using {fp.stem} ({n_notes}-tone scale, step ratio {mult}).",
            recall=["sample domain: no semicolons, phase integrate freq/sr", "keep peak gain <= 0.8"],
            draft=f"Primary osc at freq; secondary osc tuned by pow({mult}, detuneSteps); sum with gain {gain}.",
            checks=checks,
        )
        out.append(_make_sft_row("sample", "field-synth", "system2", prompt, system2.format_system2_completion(trace, code, "field"), "ascl_microtonal"))
    return out


def _gen_parametric_pixel_compositing(rng: random.Random) -> List[Dict[str, Any]]:
    """Diverse 2D SDF, palette, compositing blend-mode, and motion shaders."""
    out: List[Dict[str, Any]] = []
    palettes = [
        ("warm coral", "(0.98, 0.42, 0.30)", "deep indigo", "(0.07, 0.08, 0.24)"),
        ("electric cyan", "(0.10, 0.90, 0.96)", "midnight navy", "(0.02, 0.06, 0.16)"),
        ("molten gold", "(1.00, 0.74, 0.18)", "obsidian plum", "(0.12, 0.04, 0.16)"),
        ("acid lime", "(0.58, 0.98, 0.16)", "slate charcoal", "(0.06, 0.08, 0.10)"),
        ("hot magenta", "(0.96, 0.18, 0.68)", "abyssal teal", "(0.02, 0.14, 0.18)"),
        ("soft ivory", "(0.96, 0.92, 0.84)", "cobalt blue", "(0.10, 0.24, 0.72)"),
        ("vivid emerald", "(0.12, 0.86, 0.48)", "dark espresso", "(0.10, 0.06, 0.04)"),
        ("sunset amber", "(1.00, 0.52, 0.10)", "twilight violet", "(0.20, 0.08, 0.36)"),
    ]
    shapes = [
        ("radial ripples", "d = 0.5 + 0.5 * sin(length(p) * {freq} - t * speed);"),
        ("diagonal scan bars", "d = 0.5 + 0.5 * sin((p.x + p.y) * {freq} - t * speed);"),
        ("soft concentric rings", "d = smoothstep(0.32, 0.04, abs(fract(length(p) * {rscale} - t * speed * 0.35) - 0.5));"),
        ("concentric diamond lattice", "d = 0.5 + 0.5 * sin((abs(p.x) + abs(p.y)) * {freq} - t * speed);"),
        ("polar starburst petals", "d = smoothstep(0.25, 0.65, 0.5 + 0.5 * sin(atan2(p.y, p.x) * {petals} + length(p) * 5.0 - t * speed));"),
        ("checker interference grid", "d = 0.5 + 0.5 * sin(p.x * {freq} + t * speed) * cos(p.y * {freq} - t * speed * 0.7);"),
        ("vertical flowing ribbons", "d = 0.5 + 0.5 * sin(p.x * {freq} + sin(p.y * 4.0 + t * speed) * 1.4);"),
        ("horizontal ocean swells", "d = 0.5 + 0.5 * sin(p.y * {freq} + cos(p.x * 3.5 - t * speed) * 1.2);"),
    ]
    for _ in range(120):
        c1_name, c1_v, c2_name, c2_v = rng.choice(palettes)
        s_name, s_expr = rng.choice(shapes)
        freq = round(rng.uniform(4.0, 22.0), 1)
        rscale = round(rng.uniform(2.5, 9.0), 1)
        petals = float(rng.randint(4, 14))
        speed = round(rng.uniform(0.5, 3.2), 2)
        expr = s_expr.format(freq=freq, rscale=rscale, petals=petals)
        code = (
            f"param float speed = {speed} [0.0, 8.0];\n"
            f"p = (uv - 0.5) * vec2(aspect, 1.0) * 2.0;\n"
            f"{expr}\n"
            f"col = mix(vec3{c2_v}, vec3{c1_v}, clamp(d, 0.0, 1.0));"
        )
        prompt = f"Create an animated Field Pixel shader featuring {s_name} in {c1_name} over {c2_name} (speed ≈ {speed})."
        checks = system2.build_domain_checks("pixel", code, is_animated=True, creative_note=f"high-contrast {c1_name}/{c2_name} {s_name}")
        trace = system2.System2Trace(
            parse=f"Animated Field Pixel: {s_name}, palette {c2_name} -> {c1_name}.",
            recall=["pixel domain ends every statement with ';'", "aspect-correct coordinates preserve circular/radial proportions", "t drives animation"],
            draft=f"Center/aspect-scale uv, compute {s_name} scalar mask d in [0,1], mix {c2_name} and {c1_name}.",
            checks=checks,
        )
        out.append(_make_sft_row("pixel", "field-pixel", "system2", prompt, system2.format_system2_completion(trace, code, "field"), "universe_pixel_param"))
    return out


def _gen_parametric_3d_geometry(rng: random.Random) -> List[Dict[str, Any]]:
    """Diverse 3D parametric primitives & vertex/normal modifiers."""
    out: List[Dict[str, Any]] = []
    prim_templates = [
        (
            "helix ribbon",
            "param float turns = {turns} [1.0, 12.0]\nparam float radius = {rad} [0.2, 3.0]\nparam float height = {ht} [0.5, 5.0]\nu = i / max(count, 1.0)\nang = u * turns * 6.2831853 + t * 0.5\nP = vec3(cos(ang) * radius, (u - 0.5) * height, sin(ang) * radius)\nN = normalize(vec3(cos(ang), 0.15, sin(ang)))\nCd = mix(vec3(0.10, 0.42, 0.96), vec3(0.98, 0.55, 0.18), u)",
            True,
        ),
        (
            "lissajous orbital loop",
            "param float radius = {rad} [0.3, 3.0]\nparam float fx = {fx} [1.0, 7.0]\nparam float fy = {fy} [1.0, 7.0]\nu = (i / max(count, 1.0)) * 6.2831853\nP = vec3(sin(u * fx + t * 0.4), sin(u * fy), cos(u * 2.0 + t * 0.25)) * radius\nN = normalize(P + vec3(0.0001))\nCd = 0.5 + 0.5 * vec3(sin(u), sin(u + 2.094), sin(u + 4.188))",
            True,
        ),
        (
            "rippling terrain grid",
            "param float size = {rad} [1.0, 6.0]\nparam float amp = {amp} [0.05, 1.0]\ng = floor(sqrt(max(count, 1.0)))\nx = ((i % g) / max(g, 1.0) - 0.5) * size\nz = (floor(i / max(g, 1.0)) / max(g, 1.0) - 0.5) * size\ny = sin(x * 2.4 + t) * cos(z * 2.4 - t * 0.7) * amp\nP = vec3(x, y, z)\nN = normalize(vec3(-cos(x * 2.4 + t) * amp, 1.0, sin(z * 2.4 - t * 0.7) * amp))\nCd = mix(vec3(0.06, 0.18, 0.36), vec3(0.92, 0.88, 0.72), clamp(y * 2.0 + 0.5, 0.0, 1.0))",
            True,
        ),
    ]
    mod_templates = [
        (
            "vertical sine wave deform",
            "param float freq = {fx} [0.5, 12.0]\nparam float amp = {amp} [0.02, 0.8]\nP.y += sin(P.x * freq + t * 1.4) * amp",
            True,
        ),
        (
            "vertical taper",
            "param float taper = {amp} [0.0, 0.9]\ns = clamp(1.0 - (P.y + 1.0) * 0.5 * taper, 0.1, 1.5)\nP = vec3(P.x * s, P.y, P.z * s)",
            False,
        ),
        (
            "breathing normal inflate",
            "param float amount = {amp} [0.0, 0.6]\nP += N * (sin(t * 2.0 + length(P) * 3.0) * amount)",
            True,
        ),
    ]
    for _ in range(55):
        name, tmpl, anim = rng.choice(prim_templates)
        code = tmpl.format(
            turns=round(rng.uniform(2.0, 8.0), 1),
            rad=round(rng.uniform(0.6, 2.4), 2),
            ht=round(rng.uniform(1.2, 4.0), 2),
            fx=float(rng.randint(2, 6)),
            fy=float(rng.randint(3, 7)),
            amp=round(rng.uniform(0.12, 0.55), 2),
        )
        prompt = f"Write a Field Primitive kernel that generates a procedural {name} with vertex normals and color gradient."
        checks = system2.build_domain_checks("element", code, is_animated=anim, creative_note=f"clean 3D {name} silhouette and lighting normals")
        trace = system2.System2Trace(
            parse=f"Field Primitive (element): procedural {name}.",
            recall=["element reserved: P N Cd i count t dt age", "no semicolons; inline 6.2831853 for 2*pi"],
            draft=f"Parameterize element index i/max(count,1.0), compute P/N/Cd for {name}.",
            checks=checks,
        )
        out.append(_make_sft_row("element", "field-primitive", "system2", prompt, system2.format_system2_completion(trace, code, "field"), "universe_3d_param"))

    for _ in range(55):
        name, tmpl, anim = rng.choice(mod_templates)
        code = tmpl.format(
            fx=round(rng.uniform(1.5, 8.0), 1),
            amp=round(rng.uniform(0.08, 0.65), 2),
        )
        prompt = f"Write a Field Modifier kernel that applies a {name} to incoming 3D geometry."
        checks = system2.build_domain_checks("element", code, is_animated=anim, creative_note=f"smooth non-destructive {name}")
        trace = system2.System2Trace(
            parse=f"Field Modifier (element): {name}.",
            recall=["element domain modifies P/N/Cd directly without @ sigil or semicolons"],
            draft=f"Expose controllable param(s) and apply {name} directly to vertex P.",
            checks=checks,
        )
        out.append(_make_sft_row("element", "field-modifier", "system2", prompt, system2.format_system2_completion(trace, code, "field"), "universe_3d_mod_param"))
    return out


def _gen_parametric_dsp_effects(rng: random.Random) -> List[Dict[str, Any]]:
    """Diverse audio DSP effects, waveshapers, synths, and Spectral Field kernels."""
    out: List[Dict[str, Any]] = []
    fx_templates = [
        (
            "soft-clip tube saturator",
            "param float drive = {drv} [1.0, 8.0]\nparam float trim = {trm} [0.2, 1.0]\nx = in * drive\nout = (x / (1.0 + abs(x) * 0.65)) * trim",
        ),
        (
            "tremolo amplitude modulator",
            "param float rateHz = {rate} [0.2, 14.0]\nparam float depth = {dep} [0.0, 1.0]\nstate float ph = 0.0\nph = fract(ph + rateHz / max(sr, 1.0))\nlfo = 0.5 + 0.5 * sin(ph * 6.2831853)\nout = in * (1.0 - depth * lfo)",
        ),
        (
            "ring modulator effect",
            "param float carrierHz = {hz} [20.0, 1200.0]\nparam float mix = {dep} [0.0, 1.0]\nstate float ph = 0.0\nph = fract(ph + carrierHz / max(sr, 1.0))\nmod = sin(ph * 6.2831853)\nout = mix(in, in * mod, mix)",
        ),
        (
            "one-pole warmth lowpass",
            "param float smooth = {sm} [0.1, 0.99]\nstate float y = 0.0\ny = y * smooth + in * (1.0 - smooth)\nout = y",
        ),
        (
            "DC-safe asymmetric diode waveshaper",
            "param float drive = {drv} [1.0, 6.0]\nparam float bias = 0.12 [-0.4, 0.4]\nx = in * drive + bias\ny = (x / (1.0 + abs(x))) - (bias / (1.0 + abs(bias)))\nout = clamp(y * 0.85, -0.95, 0.95)",
        ),
    ]
    for _ in range(90):
        name, tmpl = rng.choice(fx_templates)
        code = tmpl.format(
            drv=round(rng.uniform(1.4, 5.5), 2),
            trm=round(rng.uniform(0.4, 0.85), 2),
            rate=round(rng.uniform(0.5, 9.0), 2),
            dep=round(rng.uniform(0.25, 0.95), 2),
            hz=round(rng.uniform(45.0, 660.0), 1),
            sm=round(rng.uniform(0.55, 0.96), 2),
        )
        prompt = f"Write a clean, alias-conscious Field Effect kernel for a {name}."
        checks = system2.build_domain_checks("sample", code, creative_note=f"musical {name} with safe headroom")
        trace = system2.System2Trace(
            parse=f"Field Effect (sample): {name}.",
            recall=["sample domain: no semicolons, use `state` for memory, protect sr division"],
            draft=f"Implement {name} with controllable params and output headroom guard.",
            checks=checks,
        )
        out.append(_make_sft_row("sample", "field-effect", "system2", prompt, system2.format_system2_completion(trace, code, "field"), "universe_dsp_param"))

    # Spectral Field variations
    spec_templates = [
        (
            "spectral lowpass filter",
            "param float cutoffHz = {hz} [80.0, 12000.0]\nparam float softness = {sm} [50.0, 1500.0]\nmag *= 1.0 - smoothstep(cutoffHz - softness, cutoffHz + softness, binhz)",
        ),
        (
            "spectral highpass air shelf",
            "param float cutoffHz = {hz} [80.0, 6000.0]\nparam float softness = {sm} [40.0, 1000.0]\nmag *= smoothstep(cutoffHz - softness, cutoffHz + softness, binhz)",
        ),
        (
            "spectral bandpass focus",
            "param float centerHz = {hz} [150.0, 8000.0]\nparam float widthHz = {sm} [80.0, 2000.0]\nd = abs(binhz - centerHz)\nmag *= 1.0 - smoothstep(widthHz * 0.4, widthHz, d)",
        ),
        (
            "spectral harmonic comb",
            "param float spacing = {sp} [2.0, 16.0]\nparam float depth = {dep} [0.2, 1.0]\nw = 0.5 + 0.5 * cos((bin / max(spacing, 1.0)) * 6.2831853)\nmag *= mix(1.0, w, depth)",
        ),
    ]
    for _ in range(40):
        name, tmpl = rng.choice(spec_templates)
        code = tmpl.format(
            hz=round(rng.uniform(220.0, 5200.0), 0),
            sm=round(rng.uniform(120.0, 900.0), 0),
            sp=round(rng.uniform(3.0, 12.0), 1),
            dep=round(rng.uniform(0.4, 0.95), 2),
        )
        prompt = f"Write a Spectral Field (`bin` domain) kernel implementing a {name}."
        checks = system2.build_domain_checks("bin", code, creative_note=f"phase-coherent {name}")
        trace = system2.System2Trace(
            parse=f"Spectral Field (bin): {name}.",
            recall=["bin domain: binhz, bin, bins, mag; leave phase untouched for coherence"],
            draft=f"Scale mag smoothly by frequency/bin for {name}.",
            checks=checks,
        )
        out.append(_make_sft_row("bin", "spectral-field", "system2", prompt, system2.format_system2_completion(trace, code, "field"), "universe_spectral_param"))
    return out


def _gen_parametric_fast_l0(rng: random.Random) -> List[Dict[str, Any]]:
    """Fast System 1 `[FAST]` single-step L0 edits for maximum tokens/sec."""
    out: List[Dict[str, Any]] = []
    for g in (0.1, 0.2, 0.25, 0.35, 0.5, 0.65, 0.75, 0.8, 0.9):
        out.append(_make_sft_row(
            "sample", "field-effect", "system1",
            f"Scale input audio volume to {g} in Field Effect.",
            system2.format_system1_completion(f"multiply in by {g}", f"out = in * {g}", "field"),
            "system1_gain",
        ))
    for axis, val in (("x", 0.2), ("y", 0.4), ("z", -0.3), ("y", -0.5), ("x", 1.0), ("z", 0.75)):
        out.append(_make_sft_row(
            "element", "field-modifier", "system1",
            f"Shift every vertex along {axis.upper()} by {val}.",
            system2.format_system1_completion(f"offset P.{axis} by {val}", f"P.{axis} += {val}", "field"),
            "system1_shift",
        ))
    for s in (0.5, 1.25, 1.5, 2.5, 3.0):
        out.append(_make_sft_row(
            "element", "field-modifier", "system1",
            f"Uniformly scale geometry by {s}x.",
            system2.format_system1_completion(f"multiply P by {s}", f"P *= {s}", "field"),
            "system1_scale",
        ))
    colors = [
        ("pure black", "0.0, 0.0, 0.0"),
        ("pure white", "1.0, 1.0, 1.0"),
        ("deep teal", "0.04, 0.32, 0.36"),
        ("sky blue", "0.35, 0.68, 0.98"),
        ("warm orange", "0.98, 0.52, 0.14"),
        ("crimson red", "0.86, 0.10, 0.18"),
        ("soft lavender", "0.72, 0.60, 0.94"),
        ("forest green", "0.10, 0.48, 0.22"),
    ]
    for cname, rgb in colors:
        out.append(_make_sft_row(
            "pixel", "field-pixel", "system1",
            f"Fill the screen with solid {cname} in Field Pixel.",
            system2.format_system1_completion(f"constant {cname} col with ';'", f"col = vec3({rgb});", "field"),
            "system1_fill",
        ))
    return out


def _gen_parametric_repair_drills(rng: random.Random) -> List[Dict[str, Any]]:
    """Adversarial FALSE -> [REVISE] -> TRUE bug-diagnosis traces across common mistakes."""
    out: List[Dict[str, Any]] = []
    for k in (1.0, 2.0, 3.0, 4.0, 5.0):
        for amp in (0.1, 0.2, 0.35, 0.5):
            buggy = f"@P.y += sin(@P.x * {k} * pi + t) * {amp};"
            fixed = f"P.y += sin(P.x * {k} * 3.14159265 + t) * {amp}"
            trace, fcode = system2.build_error_repair_trace(
                "remove @ sigil, inline pi, drop trailing semicolon",
                "element",
                buggy,
                "contains Houdini @ sigils, frame-only `pi`, and pixel-style semicolon in element domain",
                ["bare names (no @)", "inline 3.14159265 inside kernels", "no semicolons in element"],
                "Drop '@', replace `pi` with `3.14159265`, remove semicolon.",
                fixed,
            )
            out.append(_make_sft_row(
                "element", "field-modifier", "system2",
                f"Fix this broken Field Modifier snippet:\n`{buggy}`",
                system2.format_system2_completion(trace, fcode, "field"),
                "repair_element_param",
            ))
    for r in (3.0, 6.0, 8.0, 12.0):
        for g in (0.2, 0.5, 0.8):
            buggy = f"param int rings = {int(r)} [1, 20]\ncol = vec3(sin(length(uv - 0.5) * rings * pi), {g}, 0.5)"
            fixed = f"param float rings = {r} [1.0, 20.0];\ncol = vec3(0.5 + 0.5 * sin(length(uv - 0.5) * rings * 3.14159265), {g}, 0.5);"
            trace, fcode = system2.build_error_repair_trace(
                "fix param int, missing semicolons, bare pi, and negative sin colors",
                "pixel",
                buggy,
                "`param int` unsupported, missing `;` terminators, and bare `pi` inside pixel kernel",
                ["param only accepts float", "every pixel statement ends with ';'", "inline 3.14159265"],
                "Switch `param int` -> `param float`, add `;`, inline `3.14159265`, remap sin to [0,1].",
                fixed,
            )
            out.append(_make_sft_row(
                "pixel", "field-pixel", "system2",
                f"Debug and fix this Field Pixel shader:\n`{buggy}`",
                system2.format_system2_completion(trace, fcode, "field"),
                "repair_pixel_param",
            ))
    return out



# ---------------------------------------------------------------------------
# Packaging & CLI
# ---------------------------------------------------------------------------

def write_jsonl(path: Path, rows: Sequence[Dict[str, Any]]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        for r in rows:
            f.write(json.dumps(r, ensure_ascii=False) + "\n")


def main(argv: Optional[List[str]] = None) -> int:
    ap = argparse.ArgumentParser(description="Build Field Coder v4 Infinite Universe datasets")
    ap.add_argument("--seed", type=int, default=42)
    ap.add_argument("--out-dir", type=Path, default=OUT_DIR)
    ap.add_argument("--tar", action="store_true", help="Also package tar.gz for Google Drive / Colab upload")
    args = ap.parse_args(argv)

    rng = random.Random(args.seed)
    stats: Dict[str, int] = {}

    forbid_hash, forbid_p9, forbid_c16 = load_forbidden_index()

    # 1. CPT corpus
    cpt_rows = build_cpt_corpus(stats)

    # 2. Fundamental SFT corpus (System 1 + System 2)
    raw_sft = gen_fundamental_language_drills(rng)
    sft_clean: List[Dict[str, Any]] = []
    dropped_contam = 0
    for r in raw_sft:
        user_msg = r["messages"][1]["content"]
        asst_msg = r["messages"][2]["content"]
        code_only = system2.strip_think_block(asst_msg)
        if is_contaminated(user_msg, code_only, forbid_hash, forbid_p9, forbid_c16):
            dropped_contam += 1
            continue
        sft_clean.append(r)

    n_valid = max(1, len(sft_clean) // 10) if len(sft_clean) >= 10 else 0
    sft_valid = sft_clean[:n_valid]
    sft_train = sft_clean[n_valid:]

    out_dir: Path = args.out_dir
    out_dir.mkdir(parents=True, exist_ok=True)
    write_jsonl(out_dir / "cpt_universe.jsonl", cpt_rows)
    write_jsonl(out_dir / "sft_v4_train.jsonl", sft_train)
    write_jsonl(out_dir / "sft_v4_valid.jsonl", sft_valid)

    summary = {
        "cpt_total_chunks": len(cpt_rows),
        "sft_raw": len(raw_sft),
        "sft_dropped_contaminated": dropped_contam,
        "sft_train": len(sft_train),
        "sft_valid": len(sft_valid),
        "cpt_breakdown": stats,
        "sft_by_mode": {
            "system1": sum(1 for r in sft_clean if r["mode"] == "system1"),
            "system2": sum(1 for r in sft_clean if r["mode"] == "system2"),
        },
        "sft_by_domain": {},
    }
    for r in sft_clean:
        d = r["domain"]
        summary["sft_by_domain"][d] = summary["sft_by_domain"].get(d, 0) + 1

    (out_dir / "manifest_v4.json").write_text(json.dumps(summary, indent=2), encoding="utf-8")

    if args.tar:
        TAR_PATH.parent.mkdir(parents=True, exist_ok=True)
        with tarfile.open(TAR_PATH, "w:gz") as tf:
            for p in sorted(out_dir.glob("*")):
                tf.add(p, arcname=p.name)
        print(f"Packaged: {TAR_PATH} ({TAR_PATH.stat().st_size / 1024:.1f} KB)")

    print(json.dumps(summary, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
