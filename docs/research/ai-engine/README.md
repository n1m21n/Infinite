---
title: "AI Engine: task context and swarm coordination on bench_v3"
slug: "ai-engine"
status: "published"
owner: "namansoni"
date: "2027-01-01"
prior_art: "docs/plans/ai-engine/README.md"
commit_sha: "cfcca1d534a54bf28d54c8f10d444d94f37282e3"
---

# AI Engine: task context and swarm coordination on `bench_v3`

This study evaluates Infinite's AI-ready engine layer (`docs/plans/ai-engine/README.md`): structured task context (C4) and multi-agent swarm decomposition (C5) on the frozen `bench_v3@c111a8fc` benchmark (39 dev tasks, 81 held-out test tasks) plus a 10-task multi-domain audio-visual A/B suite.

## 1. Problem

Agents editing Infinite patches and Field/Sketch/Formula kernels fail when they guess node names, port names, or syntax conventions without structured context, and single-shot runs can struggle on multi-part audio-visual patches. We need reproducible, automated benchmarks on the frozen `bench_v3@c111a8fc` suite to measure:

1. How much structured task context (C4: node map, live state, per-kind example) improves pass rate and closeness over a bare prompt baseline.
2. Whether splitting a multi-part audio-visual ask across a swarm coordinator (C5) beats a single-agent run on pass rate and latency.

## 2. Hypotheses and Kill Criteria

| ID | Hypothesis | Metric and bar | Kill criterion | Verdict |
|---|---|---|---|---|
| **H1 (C4 context)** | Adding structured task context (`--context`) improves `bench_v3` pass rate and closeness over the no-context baseline on the same engine | Pass rate improves by ≥ 15 percentage points on `bench_v3` dev (39 tasks) and holds on held-out test (81 tasks) | < 15 pp gain on dev, or gain disappears on held-out test | **Confirmed (PASS)** (+25.6 pp on Haiku dev; +7.4 pp pass / +8.7 pp compile / +0.089 closeness on Hydrogen Medium held-out test) |
| **H2 (C5 swarm)** | Splitting multi-part audio-visual prompts across a swarm coordinator beats a single call on pass rate without unacceptable latency | Swarm pass rate > single-call pass rate on the C5 A/B suite | Swarm pass rate ≤ single-call pass rate or > 3× latency without pass-rate gain | **KILLED (FAIL)** (6/10 vs. 6/10 on Hydrogen Medium, 1.04× latency; 0/2 vs. 1/2 on Haiku pilot) |

## 3. Measurements (`bench_v3@c111a8fc` & C5 A/B)

| Run file | Arm / condition | Split | Tasks (`n`) | Pass | Pass rate | Compiled rate | Mean closeness |
|---|---|---|---:|---:|---:|---:|---:|
| `data/c1-reference-dev.json` | Reference oracle sanity check | dev | 39 | 39 | 100.0% | 100.0% | 1.0000 |
| `data/c1-haiku-dev.json` | Haiku 5.5 one-shot baseline (`c1_bench.py`) | dev | 39 | 23 | 59.0% | 64.1% | 0.6126 |
| `data/c1-haiku-dev-c4base.json` | Haiku 5.5 on Python engine, no C4 context | dev | 39 | 20 | 51.3% | 53.9% | 0.5152 |
| `data/c1-haiku-dev-c4.json` | Haiku 5.5 on Python engine + C4 context | dev | 39 | 30 | **76.9%** | **87.2%** | **0.8385** |
| `data/c1-hydrogen-test-c4base.json` | Gemini Hydrogen (Medium), no C4 context | **held-out test** | **81** | 55 | 67.9% | 76.5% | 0.7260 |
| `data/c1-hydrogen-test-c4.json` | Gemini Hydrogen (Medium) + C4 context | **held-out test** | **81** | **61** | **75.3%** | **85.2%** | **0.8150** |

### Held-out validation
- **H1 held-out test (`n = 81`, Gemini Hydrogen Medium, graded once through `c1_bench.py --replay` against shipped `Infinite.app`):** C4 task context raises pass rate from **55/81 (67.9%) → 61/81 (75.3%)** (+7.4 pp), compile rate from **76.5% → 85.2%** (+8.7 pp), and mean closeness from **0.7260 → 0.8150** (+0.0890). Largest gains appear on `field-primitive` (2/5 → 4/5), `sketch3d` (5/8 → 7/8), `inf` whole-patch generation (0/12 → 3/12), `field-synth` (3/5 → 4/5), and `field-effect` (3/5 → 4/5). The smaller absolute pp lift relative to Haiku dev (+25.6 pp) reflects Hydrogen Medium's much stronger bare baseline (67.9% vs. 51.3%).
- **H2 C5 Swarm A/B (`data/c5-swarm-hydrogen-ab.json`, `n = 10` multi-domain audio-visual tasks, graded with real headless `Infinite --edit` + `--frame` + `--audio-summary`):** Single-agent passes **6/10** (mean **6,962 ms**); C5 Swarm passes **6/10** (mean **7,244 ms**, **1.04×** latency). Both arms fail the exact same 4 tasks (`c5_av_05..08`) for the exact same reason: unknown node-type alias (`Filter`, `glow`, `chromaticaberration`, `edgedetect`). Splitting prompts across parallel specialists cannot overcome missing node-type aliases in the C4 node map.

## 4. Threats to Validity and Caveats

- **Internal validity:** Dev runs used Haiku 5.5 (`claude -p`); held-out test runs used Gemini Hydrogen (Medium) because the local Claude CLI token expired. Comparing C4 vs. no-context strictly *within* each model family isolates the C4 effect cleanly, while also testing cross-model generalization.
- **External validity:** The 10-task C5 A/V suite tests 2-domain edits over a shared 5-node starter patch; very large 20+ node multi-scene briefs could behave differently once node-type aliases are complete.
- **Construct validity:** Automated pass/closeness checks verify compilation, parameter values, and frame/audio closeness against reference outputs, which does not capture all subjective creative quality.
