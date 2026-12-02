# State of Infinite

Last updated: **2026-12-02**. Every session updates this file at the end of its work (rule in [CLAUDE.md](../CLAUDE.md)): change the rows your work touched, then the date. Detail: [OVERVIEW.md](OVERVIEW.md).

## Right now

| Item | State |
|---|---|
| `main` | compiles everywhere again (run 46920412015) |
| Same run, failed | plugin-mode UI audit on Linux gcc and macOS ("Reference in chat" greyed, not hidden, inside a DAW); Linux clang `VIEW2DTEST`, `GENSAMPLETEST` |
| `bugfix/main-green-dec02` | hides "Reference in chat" in plugin mode (audit: 0 problems); fixes 4 `VIEW2DTEST` checks; marks 3 as platform gaps; fixes the last 2 (area type first line drops by the tallest letter; pixel-aligned layers composite texel for texel); design rule allows plugin-mode hiding; on CI, not merged |
| Local machine | no builds or tests; GitHub Actions only |

## Engine

| Works | Broken or in progress | Next |
|---|---|---|
| Audio graph with delay compensation and multi-core pool; about 30 DSP kernels; VST3/AU hosting with crash guard | Cycle Shaper alias level misses its gate | get CI green and merge |
| OpenGL renderer, offline export, headless rendering | Projector frame timing misses in the heavy benchmark | projector pacing |
| Infinite as VST3/AU plugin | Windows x64 plugin validation fails on CI | find the cause |
| Metal real-time renderer, headless, behind a flag | no visible toggle; weak bounce light in closed rooms; status page and run log disagree | reconcile the two, then close Milestone 1 |
| | Audio lifecycle tests flaky on Linux | |

## Panels

| Panel | Works | Broken or in progress | Next |
|---|---|---|---|
| 2D View | layers, paint, text, effects | Linux `VIEW2DTEST`, 9 checks split: 4 were test faults (macOS font names Helvetica/Courier; a brush width compared across two random dither seeds), fixed; 3 are platform gaps shown as `[gap]` (OpenType numerals and stylistic sets need HarfBuzz; spelling is a stub on Linux and Windows); 2 engine bugs fixed: area type's first line sat one cap height down so ascenders poked above the path; a pixel-aligned layer was filtered, and on GPUs with coarse filter weights (Mesa) a texel took 1/256 of its neighbour, now read exactly. Speed target of 20 layers at 1080p under 4 ms missed | confirm on CI; HarfBuzz and a spell checker for Linux and Windows |
| 3D View | composer over node outputs | compile error on `main` (see above) | merge the fix |
| Piano Roll | per-lane editing | crawler flags: one undo that does not restore, slow first frame (about 1.2 s) | confirm and fix |
| Sample generator | generates and scores takes offline | compatibility gate fails on Linux; some style families cannot be judged by it | fix the gate failure |
| Sample Studio | slice and sample editing | crawler flags: clipped part picker, controls with no visible effect | confirm and fix |
| Mod Matrix, Arrange | in use | clipped header and overlaps; some Arrange settings have no undo step | decide which are view state |

Crawler flags (`tools/crawl/baseline.tsv`) are for review, not confirmed bugs.

## Nodes

| Works | Broken or in progress | Next |
|---|---|---|
| 403 user-facing types across 3D, effects, compositing, sources, modulators, audio, notes, synths, shader, utility, macros, prediction | Fluid divergence above its bound | fix or restate the bound |
| Save/load, modulation and teardown sweeps | Instance on Points: 3.1 ms at 10k against a 1.3 ms target | profile |
| | 457 audio parameter rows accepted as "no audible change" | review the largest: VMPC, MPC, Wavetable |
| | `node_param_audit.md` out of date; Field Modulator not referenced by any test found | regenerate, add a test |
| | Brain Source, Brain Sculpt and Apple Watch are experiments, kept out of releases | none |

## UI and UX

| Works | Broken or in progress | Next |
|---|---|---|
| One token source and shared kit; raw sliders, text inputs, colour pickers and literal colours at zero | 57 raw widget calls, 56 style colour and 16 style var pushes left | keep lowering the ratchet |
| Design ratchet on CI; macOS picture goldens | no Windows or Linux goldens; unused mixer insert chips | add goldens; owner decides on the chips |

## Research

| Works | Broken or in progress | Next |
|---|---|---|
| Three published studies, a standard and a template | `tools/research/research_lint.py` reports failures in some study READMEs | fix the READMEs |

## Plans

| Works | Broken or in progress | Next |
|---|---|---|
| Performance roadmap closed | One kit: goldens left. Real-time engine: in progress | see [plans](plans/README.md) |

## Agents and skills

| Works | Broken or in progress | Next |
|---|---|---|
| CLI, RPC, MCP, in-app chat, repo skills | `ARCHITECTURE.md` is out of date and can mislead agents | rewrite it from `engine/ARCHITECTURE_FLOWS.md` |

## Documentation

| Works | Broken or in progress | Next |
|---|---|---|
| Index by pillar on `docs/organize-context` | not merged; some code comments point to removed plan files | review and merge |
