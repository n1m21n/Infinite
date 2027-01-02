#!/usr/bin/env python3
"""Deterministic generator for Flicker-Free Pixels Modulated Set M (H3, Section 6).

Takes 100 informative kernels from blind set B, slows their internal `t` speed
to a calm baseline (0.15-0.35 Hz), and wires 1-2 knobs (`mod_phase` and/or
`spatial`) to upstream modulators (LFO sine 0.5-120 Hz, LFO saw / beat clock
2-64 Hz, or fast envelope / audio follower pulses 4-40 Hz).

Fixed seed: 20261124.
"""
import csv
import json
import math
import os
import random
import re
import sys

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
STUDY_DIR = os.path.dirname(SCRIPT_DIR)
B_CORPUS = os.path.join(STUDY_DIR, "corpus", "B.json")
B_CSV = os.path.join(STUDY_DIR, "data", "phase4-B.csv")
OUT_FILE = os.path.join(STUDY_DIR, "corpus", "M.json")

SEED_M = 20261124
COUNT_M = 100


def mod_expr(m):
    kind = m["kind"]
    hz = m["hz"]
    depth = m["depth"]
    base = m["base"]
    if kind == "lfo_sine":
        return f"({base} + {depth} * sin(6.2831853 * {hz} * t))"
    if kind in ("lfo_saw", "beat_clock"):
        return f"({base} + {depth} * fract({hz} * t))"
    if kind in ("env_pulse", "audio_follower"):
        tau = m["tau"]
        return f"({base} + {depth} * exp(-fract({hz} * t) / {round(hz * tau, 6)}))"
    return str(base)


def build_m_kernel(rng, b_item, idx):
    calm_speed = round(rng.uniform(0.15, 0.35), 3)
    code = b_item["code"]
    # Calm the kernel's internal `speed` param so flicker is driven by the wired modulator(s).
    code = re.sub(
        r"param float speed = [0-9.]+ \[0\.0, 120\.0\];",
        f"param float speed = {calm_speed} [0.0, 120.0];\nparam float mod_phase = 0.0 [-10.0, 10.0];",
        code,
        count=1,
    )
    # Inject `+ mod_phase` into the first `x = ...;` line so the knob drives the kernel's phase.
    code = re.sub(r"(x\s*=\s*[^;\n]+);", r"\1 + mod_phase;", code, count=1)

    kind = rng.choice(("lfo_sine", "lfo_saw", "beat_clock", "env_pulse", "audio_follower"))
    if kind == "lfo_sine":
        hz = round(math.exp(rng.uniform(math.log(0.5), math.log(120.0))), 3)
        depth = round(rng.uniform(0.4, 3.5), 3)
        m_phase = {"kind": kind, "hz": hz, "depth": depth, "base": 0.0}
    elif kind == "lfo_saw":
        hz = round(math.exp(rng.uniform(math.log(1.0), math.log(64.0))), 3)
        depth = round(rng.uniform(0.4, 2.5), 3)
        m_phase = {"kind": kind, "hz": hz, "depth": depth, "base": 0.0}
    elif kind == "beat_clock":
        bpm = rng.choice((120.0, 128.0, 140.0, 160.0))
        div = rng.choice((1, 2, 4, 8, 16))
        hz = round((bpm / 60.0) * div, 3)
        depth = round(rng.uniform(0.5, 2.5), 3)
        m_phase = {"kind": kind, "hz": hz, "depth": depth, "base": 0.0}
    else:
        hz = round(math.exp(rng.uniform(math.log(2.0), math.log(40.0))), 3)
        tau = round(rng.uniform(0.005, 0.045), 4)
        depth = round(rng.uniform(0.5, 3.0), 3)
        m_phase = {"kind": kind, "hz": hz, "depth": depth, "base": 0.0, "tau": tau}

    modulators = {"mod_phase": m_phase}
    oracle_code = code
    # Replace param declarations with time-varying modulator expressions for the continuous-time oracle.
    oracle_code = re.sub(
        r"param float mod_phase = 0\.0 \[-10\.0, 10\.0\];",
        f"mod_phase = {mod_expr(m_phase)};",
        oracle_code,
        count=1,
    )

    # 40% of M kernels have a 2nd modulator wired into `spatial`.
    if rng.random() < 0.4:
        base_sp = float(b_item["spatial"])
        hz2 = round(math.exp(rng.uniform(math.log(0.5), math.log(45.0))), 3)
        d2 = round(rng.uniform(0.3, min(3.0, base_sp * 0.5)), 3)
        m_sp = {"kind": "lfo_sine", "hz": hz2, "depth": d2, "base": base_sp}
        modulators["spatial"] = m_sp
        oracle_code = re.sub(
            r"param float spatial = [0-9.]+ \[0\.5, 24\.0\];",
            f"spatial = {mod_expr(m_sp)};",
            oracle_code,
            count=1,
        )

    return {
        "id": f"M-{idx:03d}",
        "source_B_id": b_item["id"],
        "seed": SEED_M,
        "calm_speed_hz": calm_speed,
        "modulators": modulators,
        "code": code,
        "oracle_code": oracle_code,
    }


def main():
    B = {k["id"]: k for k in json.load(open(B_CORPUS, encoding="utf-8"))}
    # Pick the first 100 informative kernels from blind set B.
    by_id = {}
    for r in csv.DictReader(open(B_CSV, encoding="utf-8")):
        by_id.setdefault(r["id"], set()).add(min(16, int(r["needed_F_360"])))
    inf_ids = sorted(kid for kid, nfs in by_id.items() if any(nf > 1 for nf in nfs))[:COUNT_M]

    rng = random.Random(SEED_M)
    items = [build_m_kernel(rng, B[kid], i) for i, kid in enumerate(inf_ids)]
    os.makedirs(os.path.dirname(OUT_FILE), exist_ok=True)
    with open(OUT_FILE, "w", encoding="utf-8") as f:
        json.dump(items, f, indent=2)
        f.write("\n")
    two_mod = sum(len(x["modulators"]) == 2 for x in items)
    print(f"Generated {len(items)} modulated Set M kernels (seed {SEED_M}, {two_mod} with 2 modulators) -> {OUT_FILE}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
