---
title: "AI Engine: task context and swarm coordination on bench_v3"
slug: "ai-engine"
status: "measuring"
owner: "namansoni"
date: "2026-12-02"
prior_art: "docs/plans/ai-engine/README.md"
commit_sha: "4420527bbfdb0cb6ade45a08830ffcc8f3901d00"
---

# AI Engine: early comparison runs on `bench_v3`

This folder holds the early measurement runs recorded during `feature/ai-engine` (see `docs/plans/ai-engine/README.md` and `docs/plans/ai-engine/NEXT_SESSION.md`). The study is currently in **measuring** status on the `bench_v3` development split (39 tasks); held-out test scoring across all arms is not complete yet.

## 1. Problem

Agents editing Infinite patches and Field/Sketch/Formula kernels fail when they guess node names, port names, or syntax conventions without structured context, and single-shot runs can struggle on multi-part audio-visual patches. We need reproducible, automated benchmarks on the frozen `bench_v3@c111a8fc` suite to measure:

1. How much structured task context (C4: node map, live state, per-kind example) improves pass rate and closeness over a bare prompt baseline.
2. Whether splitting a multi-part audio-visual ask across a swarm coordinator (C5) beats a single-agent run on pass rate and latency.

## 2. Hypotheses and Kill Criteria

| ID | Hypothesis | Metric and bar | Kill criterion |
|---|---|---|---|
| H1 (C4 context) | Adding structured task context (`--context`) improves `bench_v3` pass rate and closeness over the no-context baseline on the same engine | Pass rate improves by ≥ 15 percentage points on `bench_v3` dev (39 tasks) and holds on held-out test (81 tasks) | < 15 pp gain on dev, or gain disappears on held-out test |
| H2 (C5 swarm) | Splitting multi-part audio-visual prompts across a swarm coordinator beats a single call on pass rate without unacceptable latency | Swarm pass rate > single-call pass rate on the C5 A/B suite | Swarm pass rate ≤ single-call pass rate or > 3× latency without pass-rate gain |

## 3. Early Measurements (`bench_v3@c111a8fc`, dev split)

| Run file | Arm / condition | Split | Tasks (`n`) | Pass | Pass rate | Compiled rate | Mean closeness | Cost (USD) |
|---|---|---|---:|---:|---:|---:|---:|---:|
| `c1-reference-dev.json` | Reference oracle sanity check | dev | 39 | 39 | 100.0% | 100.0% | 1.0000 | $0.0000 |
| `c1-haiku-dev.json` | Haiku one-shot baseline (`c1_bench.py`) | dev | 39 | 23 | 59.0% | 64.1% | 0.6126 | $0.8155 |
| `c1-haiku-dev-c4base.json` | Haiku on Python engine, no C4 context | dev | 39 | 20 | 51.3% | 53.9% | 0.5152 | $0.0460 |
| `c1-haiku-dev-c4.json` | Haiku on Python engine + C4 context | dev | 39 | 30 | 76.9% | 87.2% | 0.8385 | $0.0407 |

**C5 Swarm pilot (`c5-swarm-ab.json`, 2 audio-visual tasks):**
- `c5_av_01`: single failed (8.6 s); swarm failed (2 slices, 6 calls, 18.6 s).
- `c5_av_02`: single compiled & passed (15.3 s); swarm failed (2 slices, 8 calls, 23.0 s).

These are early dev/pilot results only; no hypothesis is marked verified until held-out test evaluation is completed.

## 4. Threats to Validity and Caveats

- **Internal validity:** `c1-haiku-dev.json` and `c1-haiku-dev-c4base.json` use different execution harnesses (note the cost difference: $0.8155 vs $0.0460); C4 lift is therefore compared directly between `c1-haiku-dev-c4base.json` (20/39) and `c1-haiku-dev-c4.json` (30/39) on the identical Python engine.
- **External validity:** All C1 runs recorded here are on the 39-task `dev` split, not the 81-task held-out `test` split. The C5 swarm pilot has only `n = 2` tasks and is insufficient to generalize.
- **Construct validity:** Automated pass/closeness checks verify compilation and attribute/frame/audio closeness against reference outputs, which does not capture all subjective creative quality.
