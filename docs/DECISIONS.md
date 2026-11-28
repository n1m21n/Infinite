# Decisions

The owner's standing decisions that still steer work. Newest first. Add one only when it will matter
to a later session; plan-level detail belongs in the plan doc, not here.

## Product and direction
- 2026-11-28 Owner: the Arrange toolbar's view and tool settings (snap on/off, grid division, time unit, loop on/off) take no undo step, though they are saved with the patch, as snap does in most DAWs. The crawl keeps them in tools/crawl/baseline.tsv as accepted; do not raise them again.
- 2026-11-25 Owner: ledger-gaps section 13 Q1 approved ("build both"): content-aware move (move or extend a selection, fill the hole with the Remove fill) and off-canvas selection (selection bounds larger than the document) are built in Block A on feature/2d-ai-select.
- 2026-11-25 Gate: Gemini section 15 CoreML execution provider measured (tools/re-survey/ai_eval.py ep, 4 pictures): masks agree with CPU (worst IoU 0.9999) but loading the SAM encoder and BEN2 on CoreML costs +1851 MB resident against the 600 MB bar. Failed; AI selection stays on the CPU provider. Re-measure only if onnxruntime's CoreML EP memory drops.
- 2026-11-25 Owner: ledger gap-closure plan signed off (sections 1-7, internal/plans/2d-view/ledger-gaps.md): every `missing` row in the PhotoCraft ledger ends `ok` with a VIEW2DTEST check or `n/a` with an owner-agreed reason; blocks A (selection and retouch, inside the AI-selection branch), C (type, vector, layers), B (paint, history, image). New tools in it still need the owner's yes per item (section 13).
- 2026-11-25 Owner: AI selection, vector parity and agent painting plan signed off (sections 1-7, internal/plans/2d-view/ai-tools.md); "start Block 1" approves Block 1's tools (SAM 2.1 click/box in Object Selection, BEN2 Select Subject, Select and Mask, Color Range, Depth Select, Lens Blur, better Remove). Models ship as an extension pack (Settings > Extensions), never in the installer; only licences that allow commercial use; every tool keeps working offline with the classic algorithm.
- 2026-11-24 Agent (inside the signed-off plan, Block C): a node control is a `params::Row` (src/app/graph/ParamDesc.h) in a table beside its body, drawn by `Ui::DrawParams` / `Ui::DrawKnobs`; a new knob is one row, never a hand `ModSlider` / `row.Knob` call. Tables live beside the bodies, not in NodeParams.h (member pointers need the node headers). UI goldens are pages (gallery, six bodies, Settings, Mixer and Drums each with their node spawned; light and dark) and block in the hygiene harness; the hosted CI macOS step stays informational until a run shows its no-GPU renders match the goldens.
- 2026-11-24 Owner: UI formalisation plan signed off (sections 1-7, internal/plans/ui-formalisation.md): product code carries no visual decisions; blocks A token tiers + layout-call ratchet, B enum-only layout scopes, C declared param tables + blocking goldens; zero visual change, patches byte-identical.
- 2026-11-24 Agent (inside the signed-off plan): colour roles are the colour primitives; the value-named palette (`tok::pal::`) is retired and build_tokens.py refuses it. Raw layout calls outside the kit (SameLine, SetCursorPos*, Dummy, GetContentRegionAvail) are a per-file ratchet that may only fall; canvas placement is tagged `// ui-layout: canvas`.
- 2026-11-24 Owner: node-body labels stay English ("it can"): ui_audit allows the 351 in src/app/bodies/ and ParamWidgets.cpp with the reason "node body, English by owner decision 2026-11-24"; every other surface's words still go through I18n.
- 2026-11-24 Owner: every on/off row is box first, label right, on every surface (Settings, panels, node bodies, dialogs); one shared check row in the design kit, no label-left variant.
- 2026-11-24 Owner: every number with a unit on screen goes through one formatter, `UiFmt` (src/app/ui/design/UiFmt.h), with one rule per unit (internal/plans/ui-unit-table.md, defaults approved): one space before the unit except %, x and °; dB signed only for offsets; Hz becomes kHz at 1 kHz; always "BPM".
- 2026-11-23 Owner: the 2D View side panel is rebuilt around one Look stack per layer (adjustments, effects and styles in one list, one Add sheet, one Mix line, More for rare rows) and a 4-icon rail; plan signed off ("plan everything and then fix"), `internal/plans/2d-view/look-stack.md`. Develop strip and canvas handles wait for the owner.
- 2026-11-23 Agent (owner delegated "take whatever decision you want"): saturating-loops G1 verdict is "certified" when T1 or T3 proves it (both sound); svf-clip is proved by T1 only.
- 2026-11-23 Owner: natural vocal pitch correction (`natural-autotune`) added to the study queue from an external plan; needs its own sections 1-7 and sign-off before any work.
- 2026-11-23 Owner: queue a rigorous checker for stable-modulation's 4 paper filters (interval cover on A(θ) + exact rational re-check of P), to run after saturating-loops phase 0. Python only; reviewer-critique follow-up.
- 2026-11-23 Owner: saturating-loops H2 is scored over the Moog port's full cutoff range (up to fs/8), not capped at the g = 0.524 crossover found in phase 0; the crossover is reported as a finding.
- 2026-11-23 Owner: saturating-loops D3 amended: the Lur'e-Lyapunov term (T3) is the main G1 method, because sector-only (T1) provably can't certify ladders (phase 0). T1 stays as the baseline.
- 2026-11-23 Owner: saturating-loops scope amended: the literature set L may have up to 5 saturators per kernel (the tanh Moog needs 5); G and B unchanged.
- 2026-11-23 Owner: saturating-loops (C1) sections 1-7 signed off as written, D1-D5 as recommended (`docs/research/saturating-loops`).
- 2026-11-23 Owner: the next research study is C1, saturating loops (`docs/research/saturating-loops`), after stable-modulation shipped as Technical Report 2. Sections 1-7 and D1-D5 need sign-off before any building or measuring.
- 2026-11-23 Owner: flicker-free-pixels sections 1-7 signed off as written, D1-D4 as recommended (`docs/research/flicker-free-pixels`).
- 2026-11-23 Owner: stable-modulation phase 3 scores all 200 G kernels: matrices from the Field interpreter for the 125 that compile, from Python for the 75 over Field's 128-register cap. Raising the cap is left as a separate product finding (`docs/research/stable-modulation`, phase 2).
- 2026-11-23 Owner: stable-modulation sections 1-7 signed off as written, D1-D4 as recommended (`docs/research/stable-modulation`).
- 2026-11-23 Owner: open-problem research goes to the top two: proven-stable modulation (`docs/research/stable-modulation`) and flicker-free pixels (`docs/research/flicker-free-pixels`). Sections 1-7 of each need sign-off before any building or measuring.
- 2026-10-31 Owner: exception to the 3D View's "no add menu": the Shift+A / + menu (node, camera, light, HDRI, new scene) stays in the 3D View. It only adds scene items and lights/cameras the canvas already has; the panel still never models.
- 2026-10-30 Owner: the 3D View is approved: a final-stage composer over node outputs. Right-click a 3D node to add it; arranging never writes back to the node; cameras and lights are the existing nodes; transparent until a world is set; it renders a camera for a chosen duration. Not a Blender replacement: no modelling and no add menu. Plan: `docs/plans/3d-view/README.md`.
- 2026-10-30 Owner: the Terminal is approved: a real terminal in the right rail, an `infinite` command with full parity (every panel, command and setting gets a verb), expert `code` tools for Field, Sketch, Sketch 3D, GLSL and formulas, and patch generation from the terminal. Coding agents are the user's own; none ships with Infinite. Plan: `docs/plans/terminal/README.md`.
- 2026-10-30 Owner: the Generate Samples project is reopened; the 2026-10-30 close doc closed only the fix pass after the 2/10 review. Work list and order: `docs/plans/data-universe/PLAN-2026-10-30.md`.
- 2026-10-30 Owner: acoustic instruments go to execution (research done, `docs/prior-art/physical-models-2026-10-29.md`): String gets a fitted body table, pick filter and bow controls; a new Piano node and a new Wind node (reed / jet / lip) are approved. STK's patent notice is accepted (as recorded in IMPROVEMENT-PLAN §9). Each instrument joins the generator only after it passes its family test.
- 2026-10-30 Owner: the dots feature is abandoned. No more work wiring dots to learned models (IMPROVEMENT-PLAN §10 is dropped).
- 2026-10-30 Owner: the 40-pair blind test and the 40 mood clips are abandoned. Bars that depended on them are judged by the machine measures alone.
- 2026-10-30 Owner: local learning (close doc §5: learning/ folder, takes outcome log, MIDI record, audio features, nightly user_profile.json, off switch and Forget me) is approved to build. Once it works, a starting profile built from the owner's own collected data ships with the installer so a new player starts from it, not from the style cards alone (features only, never raw audio or MIDI).
- 2026-10-30 Owner: the goal is a generator that really learns (neural models where they beat the simpler ones on held-out data), not hand rules with a neural critic on top.
- 2026-10-29 Owner: the Sample Studio is a self-contained "Sampler pro" editor. Editing (zoom, slices, per-slice gain/pitch/stretch/compress/fades/shaping, colours) happens inside it and never changes the canvas; the result goes into the patch as a node (Sampler, Slicer, ...) or as files, and modulation applies only after that. Studio work is saved in the patch. Spec: `docs/plans/sample-studio/SLICE-EDITOR.md`, phases 1-6 approved.
- 2026-10-29 Agent (owner delegated the call): note density is judged per style family, each against a corpus of its own kind. Styles built on dense 16th lines (acid, industrial techno, neurofunk, gabber) are not scored against the pop/rock MIDI corpus; until a genre-matched electronic corpus exists they read "no matched reference", never a pass. The bar itself does not move, the generator is not thinned to fit, and today's whole-corpus MISS stays on record.
- 2026-10-29 Agent (owner delegated the call): sound words (C4) in three tiers, from `feel/words_eval2.json` (AUC held out by pack). Heard (>= 0.75, Infinite may tag a sound with it): sub, distorted, mellow, punchy, digital. Close (0.70-0.75, kept and worked on, never claimed yet): dark, warm, heavy, dusty, analog. Name-only (the word follows the pack, not the audio; search by preset name only, never a claim about the sound): clean, soft, airy, light, wide, metallic, thin, wet, smooth, and every other word under 0.70 until it reaches 0.75.
- 2026-10-24 Owner: Visual art and library generator work must be creative, grounded in authentic art movements (the art taxonomy in `tools/spread/art_taxonomy.py`: Risograph Manga, Ukiyo-e Woodblock, 1-Bit Ditherpunk, Swiss Neo-Brutalism, Chavetta Collage, Analog CRT, Liminal Void, etc.), and never default to esoteric mathematics or raw differential equations. Visuals do not need to be audio-reactive; pure visual and pixel art stands on its own.
- 2026-10-24 Owner: P8 Phase 3 is approved: Displacement gets a Noise source (5a), Feedback carries
  geometry (5b), and Point Trails is a new node (5c). Plan: `docs/plans/gpu-points/README.md`.
- 2026-10-23 Owner: a group is a block. There is no separate "Make block": every group has a power
- 2026-10-23 Owner: Session works like GarageBand's Live Loops. Session Audio is its own audio mode (twin of Timeline Audio On): only launched clips play, the Timeline's clips stay silent. Clicking a playing or queued clip or scene stops or takes it back on the grid; Stop All stays in the toolbar. The Session has its own launch quantize, 1 bar by default. Launch modes are Trigger and Gate (Toggle retired: Trigger now stops on a second click). Scenes can play in order with "Then Play Next Scene". Record writes the performance to the Timeline and Render Take renders that span, audio and video, to a folder the user picks.
  button in its frame, and off means its nodes stop cooking and go silent (fade out).
- 2026-10-23 Owner: ASIO on Windows ships under Steinberg's proprietary ASIO licence (the owner signs
  the agreement); the SDK is fetched at build time, never committed. Quantized restart (E1) stays.
  The Session view of the Timeline (P5) is approved to build.
- 2026-10-23 Owner: the NOW page, the quest ledger and the roadmap board are retired. Work is
  tracked in plan docs and git; owner decisions live here.
- 2026-10-22 Agent (owner asked): credit travels in three layers. Exported audio, images, video and
  patches carry a "Made with Infinite" note in their metadata (Settings > Audio > Credit Infinite in
  exported files, on by default). Metadata only: nothing drawn or mixed in, no copyright claim over
  user work. Agent tool results and the MCP handshake carry an `attribution` object. Wording lives in
  `src/core/Provenance.h`; `tools/credit/check_credit.py` checks it.
- 2026-10-14 Owner: Infinite is a design instrument and also a live instrument, balanced, never
  one-sided.
- 2026-10-13 Owner: reopening a patch need not be identical; the software evolves with the user and
  a show is a holistic art experience, not a replay. User patches only need to open, play and show
  a picture.
- 2026-10-13 Owner: pack and app updates must be seamless. The extensions catalog has its own
  release tag `extensions`; `tools/release/publish_extensions.py` is the one publish route. Each
  extension installs live into the running app; extensions never ship inside the app bundle.
- 2026-10-13 Owner: Analog's oscillators meet the aliasing probe targets (non-harmonic <= -80 dB at
  MIDI 60/96/108) even though saved Analog patches sound cleaner; no legacy flag for the old sound.
- 2026-10-12 Owner: a release is judged by quality (escaped fixes, reverts, known test failures,
  crashes, bug issues), not downloads; reach is context only.
- 2026-10-11 Owner: success order is income > reach > art/name > learning.
