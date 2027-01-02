---
description: "Pre-registered evaluation of Infinite's AI-ready engine layer (C4 structured task context and C5 multi-agent swarm) across bench_v3 (39 dev + 81 held-out test tasks) and a 10-task multi-domain audio-visual suite: H1 (C4 context) is confirmed (+25.6 pp on Haiku dev, {{hydLift}} pass / +8.7 pp compile on Gemini Hydrogen Medium held-out test), while H2 (C5 swarm) is killed ({{swSwarm}} vs. {{swSingle}} single-agent, {{swLatRatio}} latency)."
seo_title: "AI Engine: task context and swarm coordination | Infinite Research"
keywords: "AI agents, structured context, multi-agent swarm, headless DAW, patch editing, Field language, bench_v3, Gemini Hydrogen"
series: "Infinite Research · Technical Report 8"
version: "1.0"
prereg_commit: "4420527b"
outcome: "H1 confirmed (C4 context: {{haikuLift}} dev, {{hydLift}} held-out test) · H2 killed (C5 swarm: {{swSwarm}} vs {{swSingle}})"
abstract: "General-purpose AI models already write valid Field DSP and shader code, yet fail frequently when editing live Infinite patches because they guess node type names, parameter keys, or edit-call syntax. We evaluate two engine-side interventions from Infinite's AI Engine plan on the frozen bench_v3 suite (39 dev tasks, 81 held-out test tasks) and a 10-task multi-domain audio-visual A/B suite: C4 structured task context (injecting live patch state, a relevant node map, and one worked example per kind) and C5 multi-agent swarm coordination (decomposing audio-visual briefs into parallel specialist slices merged topologically). H1 (C4 context) is confirmed across two model families: on Haiku 5.5 dev (n = 39), C4 raises pass rate from {{haikuBase}} to {{haikuC4}} ({{haikuLift}}); on the unseen 81-task held-out test split with Gemini Hydrogen (Medium), C4 raises pass rate from {{hydBase}} to {{hydC4}} ({{hydLift}}), compile rate from {{hydCompBase}} to {{hydCompC4}}, and mean visual/audio closeness from {{hydCloseBase}} to {{hydCloseC4}}. H2 (C5 swarm) is killed: across 10 multi-domain audio-visual tasks on Gemini Hydrogen (Medium) graded via headless Infinite --edit, --frame, and --audio-summary, single-agent and swarm tie at {{swSingle}} vs. {{swSwarm}} ({{swLatRatio}} latency), failing the exact same 4 tasks due to missing node-type aliases rather than prompt complexity."
---

## Introduction

Infinite's AI Engine [@aiengineplan] separates *who writes the code* (FieldCoder [@fieldcoder] or any frontier model) from *the engine interface that lets any AI control the DAW reliably*: one unified verb set (`add`, `set`, `connect`, `look`, `place`, `camera`, `light`, `check`, `undo`), headless `--edit`, structured task context (C4), and an optional multi-agent swarm coordinator (C5).

The rule for Block C is strict: **measure first, keep a change only if the benchmark score goes up.**

## Pre-registered hypotheses and verdicts

[[fig:hypotheses]] summarizes both pre-registered hypotheses across `bench_v3@c111a8fc` and the C5 multi-domain audio-visual suite.

<div data-fig="hypotheses"></div>

## H1: Structured task context (C4) holds on held-out test

[[fig:runs]] compares bare prompts against C4 structured task context (`--context`: live patch node table, matched node-map entries, and one worked example per kind) on both the 39-task dev split (Haiku 5.5) and the unseen 81-task held-out test split (Gemini Hydrogen Medium, graded through `c1_bench.py --replay` against shipped `Infinite.app`).

<div data-fig="runs"></div>

### Key findings on H1

1. **Consistent gain across model families:** On Haiku 5.5 (dev), C4 lifts pass rate by **{{haikuLift}}** (`{{haikuBase}} → {{haikuC4}}`). On the stronger Gemini Hydrogen (Medium) base model across 81 unseen test tasks, C4 still lifts pass rate by **{{hydLift}}** (`{{hydBase}} → {{hydC4}}`), compile rate by **+8.7 pp** (`{{hydCompBase}} → {{hydCompC4}}`), and mean visual/audio closeness from **{{hydCloseBase}} → {{hydCloseC4}}**.
2. **Where C4 helps most:** On held-out test, C4 lifts `field-primitive` (2/5 → 4/5), `sketch3d` (5/8 → 7/8), `inf` whole-patch generation (0/12 → 3/12), `field-synth` (3/5 → 4/5), and `field-effect` (3/5 → 4/5).
3. **Remaining bottleneck:** Whole-patch `.inf` generation (`3/12` even with C4) fails almost exclusively on unknown node-type aliases (`Bloom`, `Kaleidoscope`, `Filter`, `Threshold`, `Halftone`) — pointing directly to expanding the C4 node-map alias table.

## H2: C5 Swarm is killed on 10 multi-domain A/V tasks

[[fig:swarm]] compares one single-agent `Gemini Hydrogen (Medium)` call with C4 context against the C5 Swarm coordinator (decomposing visual vs. audio slices in parallel and merging via `merge_c2_calls`) across 10 multi-domain audio-visual briefs, graded end-to-end with real headless `Infinite --edit`, `--frame`, and `--audio-summary`.

<div data-fig="swarm"></div>

Single-agent and C5 Swarm tie at **{{swSingle}} vs. {{swSwarm}}** (**{{swLatRatio}}** latency), and both arms fail the **exact same 4 tasks** (`c5_av_05..08`) for the exact same reason: unknown node-type aliases (`Filter`, `glow`, `chromaticaberration`, `edgedetect`). Splitting a brief across parallel specialists does not solve missing node-type aliases, so H2 is **killed** and C5 Swarm is not shipped as a default path.

## Conclusion and engineering action

- **Keep C4 structured task context:** Proven on both dev (+25.6 pp on Haiku) and 81 unseen held-out test tasks (+7.4 pp pass / +8.7 pp compile on Gemini Hydrogen Medium).
- **Kill C5 Swarm as a default:** Zero pass-rate gain over a single call on multi-domain A/V briefs (6/10 vs. 6/10).
- **Highest-leverage engineering next step:** Expand the C4 node-map alias resolver (`Filter` → `Audio Filter`, `glow` → `Bloom` / `Glow`, `chromaticaberration`, `edgedetect`, `halftone`) — that single fix resolves all 4 shared H2 failures and most remaining `inf` failures in H1.
