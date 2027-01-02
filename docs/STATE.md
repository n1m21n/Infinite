# State of Infinite

Last updated: **2027-01-02**. Detail: [OVERVIEW.md](OVERVIEW.md).

## Right now

| Item | State |
|---|---|
| Release | **v2.5.1** shipped on `origin/main` |
| Static preflight (`tools/ci/preflight.py --fast`) | **7/7 PASS** (`drift`, `workflows`, `nodeshots`, `i18n`, `manuals`, `parity`, `steps`) |
| Research gate (`tools/research/research_lint.py`) | **11/11 PASS** (all study READMEs, `ARTIFACT.md`, and `provenance.json` valid) |
| Design & key gates | `keys_gate.py`: **0 problems**; `panel_contract.py`: **PASS** (10/10 panels); `ratchet.py`: **PASS** (0 literal colours, 1 raw widget, 10 style colours, 6 style vars — zero raw `ImGui::PushStyle*` outside the kit) |
| Local machine | Apple M2 8 GB; one heavy job at a time via `scripts/ibuild.py` |

## Engine

| Works | Broken or in progress | Next |
|---|---|---|
| Audio graph with delay compensation and multi-core pool; about 30 DSP kernels; VST3/AU hosting with crash guard; Cycle Shaper 500 Hz alias bug fixed (`972b94c3f`: −92.41 → −138.75 dB); shared zero-latency `AsymTanhAdaa` rolled out to 5 analog effects (`17de95bad`, `5bd4f7fa6`); `SamplePreviewPlayer` TSan race, `AudioEngine` startup gap race, and Linux planar channel-1 zeroing bug fixed | Confirm Linux lifecycle CI under TSan | confirm on CI |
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
| 403 user-facing types across 3D, effects, compositing, sources, modulators, audio, notes, synths, shader, utility, macros, prediction; Fluid multigrid solver upgraded (coarser levels + obstacle-aware prolongation + multi-V-cycle: CPU twin 120-iter divergence `0.00916 / 0.02823 → 0.000011`, awaiting GPU CI confirmation) | Fluid GPU `COMPAUDIT` confirmation on CI | confirm on CI |
| Save/load, modulation and teardown sweeps | Instance on Points: CPU `PointPose`/`Rebuild` cut 2.07× (`f43b53066`: 494.1 µs → 238.6 µs at 10k points); full-frame 3.1 ms vs 1.3 ms target awaiting end-to-end re-profile | re-profile full frame |
| | 457 audio parameter rows accepted as "no audible change" | review the largest: VMPC, MPC, Wavetable |
| | `node_param_audit.md` out of date; Field Modulator not referenced by any test found | regenerate, add a test |
| | Brain Source, Brain Sculpt and Apple Watch are experiments, kept out of releases | none |

## UI and UX

| Works | Broken or in progress | Next |
|---|---|---|
| One token source and shared kit; raw sliders, text inputs, colour pickers, literal colours, and raw `ImGui::PushStyle*` at zero | 1 raw widget call (`##arrangeRenderPopup`), 10 `ed::` style colour and 6 `ed::` style var pushes left | keep lowering the ratchet |
| Design ratchet on CI; macOS picture goldens | no Windows or Linux goldens; unused mixer insert chips | add goldens; owner decides on the chips |

## Research

| Works | Broken or in progress | Next |
|---|---|---|
| Eight published studies (`aliasing-aware-field`, `stable-modulation`, `saturating-loops`, `one-meaning`, `flicker-free-pixels`, `spectral-field`, `natural-pitch`, `ai-engine`) indexed in `sitemap.xml` & `llms.txt` (`92595724d`); `SpectralFieldEngine.cpp` transient-smearing bug fixed (`9be26c802`); C4 node-type alias map expanded (`ebcec31cd`, 4/4 H2 failures fixed); `tools/research/research_lint.py` passes **11/11** | Open studies: `eeg-prior-free-pixels` (pre-registered, Colab), `proof-of-done` (framing) | Run `eeg-prior-free-pixels` on Colab or frame `proof-of-done` |

## Plans

| Works | Broken or in progress | Next |
|---|---|---|
| Performance roadmap closed | One kit: goldens left. Real-time engine: in progress | see [plans](plans/README.md) |

## Agents and skills

| Works | Broken or in progress | Next |
|---|---|---|
| CLI, RPC, MCP, in-app chat, repo skills; `ARCHITECTURE.md` rewritten to match current modular `src/` layout | Keep `ARCHITECTURE.md` synced as new `src/app/` or `src/engine/` modules land | none |

## Documentation

| Works | Broken or in progress | Next |
|---|---|---|
| Index by pillar on `docs/organize-context` | not merged; some code comments point to removed plan files | review and merge |
