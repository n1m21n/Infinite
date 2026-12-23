# Infinite: overview

What is in this repository, as read on 2026-12-02 at commit `e3730758`. Paths are relative to the repo root. This was a reading study: nothing was built or run for it, and CI results quoted are from GitHub Actions runs of that day. Current status is in [STATE.md](STATE.md); the document index is [README.md](README.md).

Brain Source, Brain Sculpt and the Apple Watch node are experiments only. They are not release features.

## 0. Layout

Source (`src/`): about 1,136 files, 662k lines.

| Folder | Lines | Holds |
|---|---|---|
| `src/app` | 299k | UI, panels, node bodies, graph glue, self-tests |
| `src/nodes` | 146k | node implementations |
| `src/core` | 104k (+ subfolders) | graph base, patch, modulation, CLI, mesh tools |
| `src/core/field` | 24k | Field language |
| `src/platform` | 45k | macOS, Windows, Linux layers |
| `src/audio` | 44k | audio engine and DSP |
| `src/plugin` | 11k | Infinite as VST3/AU |
| `src/engine` | 9k | real-time renderer |

## 1. Core engine

### 1.1 Layers and threads
- `docs/engine/ARCHITECTURE_FLOWS.md`: layers from platform up to the test harness; threading rules.
- `ARCHITECTURE.md`: longer map with symbol anchors. **Stale:** it still describes `src/main.cpp` as about 105k lines; the code has since been split into `src/app/`.

| Thread | Job |
|---|---|
| Audio callback | process the graph; no allocation, no locks |
| Main | modulation → cook visual nodes → ImGui → GL |
| Workers | offline renders, ML, loading, audio graph pool |

Cross-thread hand-off: `src/audio/ParamMailbox` (one atomic slot per parameter) and `SampleSlot` (pending / active / retire).

### 1.2 Audio engine
| Part | Path |
|---|---|
| Graph order, pooled buffers, 32 inputs per node, delay compensation | `src/audio/AudioEngine.{h,cpp}` |
| Node contract (`ProcessBlock`) | `src/audio/AudioNode.h` |
| Multi-core graph | `src/audio/AudioWorkerPool` |
| About 30 DSP kernels (filters, dynamics, delays, reverbs, convolution, spectral, modal, HRTF, FFT, oversampling) | `src/audio/dsp/` |
| Effect table (one node class, many effects) | `src/audio/EffectDefs`, `AudioEffectNode` |
| Wavetables (12 tables, 8 frames, 10 mips) | `src/audio/Wavetable` |
| Transport clock | `src/core/Transport` |
| Timeline, session grid, MIDI import | `src/arrange/` |
| VST3 / AU hosting with crash guard | `src/platform/PluginVST3*`, `PluginCrashGuard` |

### 1.3 Rendering
| Part | Detail | Path |
|---|---|---|
| Node graph | pull-based, memoised once per frame | `src/core/INode.h` |
| Main renderer | OpenGL 3.3 core | `src/app/Startup.cpp` |
| Real-time engine | scene is plain data; raster, live and path-traced "settle" paths | `src/engine/Scene.h`, `rhi/Rhi.h` |
| Metal backend | about 5,000 lines | `src/engine/rhi/MetalDevice.mm` |
| Vulkan backend | behind `INFINITE_VULKAN` | `VulkanDevice.cpp` |
| Other platforms | stub, so they use the GL renderer | `RhiStub.cpp` |
| Plan and log | Phases 0-5 | `docs/plans/realtime-engine/{PLAN,AUTORUN,README}.md` |

Engine state and gaps:
- `README.md` there (2026-11-10): R0-R4 built headless plus one R5 step; Milestone 1 not closed; behind `INFINITE_LIVE_ENGINE`, no visible toggle. `AUTORUN.md` logs later work up to 2026-11-20 (area lights, IES, light linking, caustics, fog, weathering, skin, instancing), so the README may lag.
- Listed gaps: bounce light in closed rooms; one carpet scene at 0.4 fps.
- Quality gate against Blender: `tools/blender-ab`.

### 1.4 Features built on the engines
- Modulation, expressions, expression globals: `src/core/{Modulation,Expression,ExprGlobals}`
- Patch format, schema, undo text: `src/core/{Patch,PatchSchema,PatchJson,UndoDescribe}`
- Control from outside: `src/core/{OscControl,RemoteControl,InfiniteCli,HeadlessJob}`, RPC in `src/app/graph/Rpc.cpp`
- Offline render and export: `src/app/graph/OfflineGraph.{h,cpp}`, `src/arrange/`, platform media writers
- 3D tooling: `src/core/{EditMesh,Sculpt,Skinning,UVProject,Bvh,BrushEngine,GltfImport,PlyPoints,GpuPoints}`
- Infinite as a plugin (VST3/AU, one process per instance): `src/plugin/{engine,ipc,shell}`
- Output: NDI, Syphon/Spout, MIDI out, head tracking: `src/platform/`
- Licence, self-update, extension packs, share bundles: `src/core/{License,SelfUpdate,Extensions,ShareBundle}`
- Performance work: `docs/plans/HIGH_PAYOFF_ROADMAP.md` (closed-editor plugin CPU about 111% → under 0.4%, RAM 294 → 120 MB)

## 2. Panels

All under `src/app/panels/`.

| Panel | Files (approx. lines) | What it does |
|---|---|---|
| 3D View | `View3DPanel.cpp` (10.8k) | final-stage composer; arranges node outputs, never writes back into them |
| 2D View | `View2D*.cpp` (Layers 2.7k, Paint 2.2k, Bars 2.2k, Text 2.0k, Effects 1.8k, ...) | layer-based image editor over Scene 2D |
| Chat | `ChatPanel.cpp` (5.9k) | chat face over agent CLIs |
| Arrange | `ArrangePanel`, `ArrangeSessionGrid`, `ArrangeSession`, `ArrangeRender` (about 10k) | timeline, session grid, export |
| Sample Studio | `SampleStudioPanel.cpp` (3.7k) | sample and slice editing, docked |
| Piano Roll | `PianoRollPanel.cpp` (3.7k) | one page per MIDI lane |
| Curve Editor | `CurveEditorPanel.cpp` (2.8k) | MSEG curves |
| Performance | `PerfPanel.cpp` (2.6k) | performance matrix, MIDI learn |
| Field Patcher | `FieldPatcherPanel.cpp` (2.2k) | boxes ↔ Field code |
| Mixer | `MixerPanel.cpp`, `MixerRender` | desk-style mixer |
| Settings | `SettingsWindow.cpp` | |
| Drum | `DrumPanel.cpp` | Drum Sequencer face |
| Terminal | `TerminalPanel.cpp` + `src/core/term` | real shell inside the app |
| Others | Help, Library, Mod Matrix, Viewport, History, Find (Cmd+F), Templates, Diagnostics, CLI setup | |

### 2.1 State and gaps
| Panel | Tests | Gaps found |
|---|---|---|
| 2D View | `View2DParityTests`, `View2DSelfCheck*`, `tools/parity/` | Parity with its reference editor was recorded closed on 2026-11-27. **On Linux CI today `VIEW2DTEST` fails 9 checks**, mostly text and font ones (tabular numerals, stylistic sets, PostScript names, missing-font warnings, spelling, area type), plus layer export resampling and a brush curve. Speed target (20 layers at 1080p under 4 ms) is a listed known miss (`known-test-failures.txt`). Crawler also flags one GL error, one missing undo step, one toggle that does not toggle |
| 3D View | `View3DNavTests` and View3D self-checks | No open TODO or "not supported" notes found in the panel file. One CI compile error (clang parentheses, line 6621) breaks `origin/main`; fixed on `bugfix/ci-green-dec02`, not merged |
| Piano Roll | `src/arrange/PianoRollCheck.cpp` | Crawler: one undo that does not restore (`##add`) and a very slow first frame (about 1.2 s) |
| Sample Studio | crawler | Part picker clipped; its options and the tool picker change nothing under the crawler; Rewind / Open / bars unit show no effect |
| Mod Matrix | `ModAudit` | Clipped "Confidence" header; overlaps on some pages; column headers click with no effect |
| Arrange | self-tests | Snap, loop, time unit, grid division and render folder change the project with no undo step (may be intended view state) |
| Show Set, Settings | crawler | "Click does nothing" rows; likely stubbed file dialogs, not checked |

Crawler rows come from `tools/crawl/baseline.tsv`. They are flags for review, not confirmed bugs.

### 2.2 Sample generator ("Generate Samples" node and Sample Studio)

The node builds a private patch from a style and a seed, renders it offline on a worker thread and saves the result as a recipe (`src/app/graph/GenerateSamplesNode.{h,cpp}`, `SampleStyles.{h,cpp}`). Takes are scored before they are kept.

Gaps: `GENSAMPLETEST` fails on the Linux CI run of 2026-12-02.

## 3. Nodes

### 3.1 How a node is defined and registered
1. A class derived from `INode` (`src/core/INode.h`), with image, audio, note, geometry or modulator mix-ins. Files in `src/nodes/`, `src/audio/`, `src/app/graph/`.
2. Registered in `src/app/graph/NodeRegistry.cpp` (`app::RegisterNodes`) with `REGISTER_NODE(Class, Name, "Category")`; shapes, geometry ops, effects and filters register in loops over tables (`GetEffectDefs`, `GetFilterDefs`).
3. Factory: `src/core/NodeFactory.{h,cpp}` (name → constructor; first registration wins; duplicates are tracked).
4. Controls: `src/app/graph/NodeParams.h`, drawers in `src/app/bodies/`; registering a `ParamRef` makes a control modulatable.
5. Saving: `VisitParams`; patches store the type name.
6. Visibility: `IsUserSpawnable` (`src/app/graph/Core.cpp`) hides some types (Group, Field Graph, selection ops, platform-only ones, experiments in release builds).

Reference data: `tools/website/data/node_types.json` and the generated table in `.claude/skills/infinite-patch-authoring/SKILL.md`.

### 3.2 Full list
405 types in the table, of which 2 are experiments (Brain Source, Brain Sculpt), leaving **403**.

**3D (106):** 3D View, Armature, Array, Arrow 3D, Audio Displacement, Audio Ribbon, Bake, Bevel, Camera, Capsule, Cloth, Cone, Cube, Curve, Curve Ops, Cylinder, Decimate, Delaunay Mesh, Delete, Delete Selected, Depth Projection, Difference, Disc, Displacement, Distribute Points in Grid, Distribute Points on Faces, Dodecahedron, Edit Mesh, Explode, Extrude, Extrude Selected, Feedback 3D, Field Modifier, Field Primitive, Fur, Gear 3D, Geometry, Group 3D, HDRI, Helix, Icosphere, Image to Points, Inset, Instance on Points, Intersect, Join Geometry, Klein Bottle, L-System, Light, Liquid, Mapping, Material, Merge by Distance, Mesh to Edges, Mesh to Faces, Mesh to Points, Metaballs, Mirror, Mobius Strip, Model 3D, Normals, Null 3D, Ocean, Octahedron, Particle System, Plane, Point Trails, Points to Vertices, Prism, Proximity Lines, Pyramid, Render 3D, Resynthesize 3D, Revolve, Rigid Bodies, Rounded Cube, Sand, Screw, Sculpt, Select, Set Vertex Color, Sketch 3D, Smoke, Smooth, Solidify, Sphere, Star 3D, Subdivide, Supershape, Sweep, Switcher 3D, Tetrahedron, Text 3D, Torus, Torus Knot, Transform, Transform Selected, Triangulate, Tube, Twist, Union, UV Project, Voronoi Cells, Wind Field, Wireframe, Wrap

**Effects (53):** Resynthesize, addnoise, bloom, boxblur, convolve, crop, crystallize, diffuse, diffuseglow, displace, edge outline, edge sobel, emboss, extrude, facet, fibers, field blur, fragment, gaussianblur, glitch, halftone, hsb hsl, iris blur, kaleidoscope, lens flare, lensdistortion, lighting effects, liquify, mezzotint, mirror tile, motionblur, normal map, oil paint, path blur, pinchpunch, pixelate, pointillize, radialblur, reduce noise, relight, ripple, shape blur, smart blur, spin blur, symmetry, tiles, tilt shift, trace contour, twirl, unsharpmask, vignette, wind streaks, zigzag

**Compositing (42):** Audio Color Ramp, Blend, Color Ramp, Comment, Curves, Feedback, Fit, Fluid, Group, Layer Stack, Null, Optical Flow, Reaction Diffusion, Remove Background, Scene 2D, Switcher, Time Machine, Trails, Viewport, Volume, alpha from luma, alpha invert, alpha levels, chroma key, color adjustments, coloroverlay, dither, dropshadow, exposure, gradientmap, invert, lookup, luma key, lut, opacity, outerglow, posterize, premultiply, set alpha, show alpha, threshold, transform

**Source (36):** Arrow, Audio Texture, Blob, Chevron, Circle, Crescent, Cross, Draw, Ellipse, FieldPixel, Formula, Gear, Heart, Hexagon, Image Source, Line, Noise, Pie, Polygon, Ramp, Rectangle, Ring, Rounded Rect, Shadertoy, Shape, Sketch, Slideshow, Star, Superellipse, Teardrop, Text, Texture, Triangle, VMPC, Video, Video In

**Modulators (35 + 1 experiment):** Audio Analyze, Audio File, Audio to CV, CV Recorder, CV to Pitch, Compare, Constant, Envelope, Face Track, Field Modulator, Geometry Table, Hand Track, Image Analyze, Invert, LFO, Logic Gate, MIDI CC, MIDI Trigger, MSEG, Math, Mod Curve, Mod Depth, Note Expression, Note to CV, Null Modulator, Palette, Path, Pattern, Pose Track, Random, Range to Range, Smoothing, Velocity to CV, Vibrato, Voice Spread

**AudioEffects (31):** Audio Filter, Bitcrush, Chorus, Convolution Reverb, Cycle Shaper, Delay, Drive, Dynamics, EQ, Field Effect, Flanger, Formant Filter, Frequency Shifter, Key-Snap, Limiter, Phaser, Pitch Shifter, Plugin, Resonator Bank, Reverb, Ring Mod, Saturator, Shape Resonator, Spec Blur, Spectral Field, Spectrum Slide, Stereo, Stutter, Transient Shaper, Tremolo, Wavetable Shaper

**Notes (25):** Arpeggiator, Bouncing Balls, Chorder, Field Notes, Gate, Glide, Humanizer, Keyboard, MIDI File, MIDI Notes, Note Capturer, Note Echo, Note Filter, Note Merge, Note Router, Note Sequencer, Note Stack, Note Strum, Note Switcher, Note Transpose, Piano Roll, Pitch Bend, Quantizer, Random Note Generator, Velocity Curve

**Synths (23):** Analog, Drum Sequencer, Equation Synth, FM, Field Synth, Generate Samples, Grain Molder, Granular, Looper, MPC, Metallic, Molder, Oscillator, Partials, PaulStretch, Piano, Sampler, Slicer, Spectral Synth, String, Wave Terrain, Wavetable, Wind

**Shader (21):** Shade Brick, Shade Bump, Shade Checker, Shade Combine, Shade Coord, Shade Curves, Shade Fresnel, Shade Geometry, Shade Gradient, Shade Image, Shade Layer Weight, Shade Map Range, Shade Mapping, Shade Math, Shade Mix, Shade Noise, Shade Normal Map, Shade Ramp, Shade Separate, Shade Vector Math, Shade Voronoi

**Utility (18):** Audio In, Audio Meter, Audio Out, Blend Audio, Field Graph, Gain, MIDI Out, Mixer, NDI In, NDI Out, OSC Receive, OSC Send, Output, Projection, Spatial Mixer, Splitter, Syphon In, Syphon Out

**Macros (9):** Macro Bipolar Knob, Macro Knob, Macro NumBox, Macro Radio Selector, Macro Slider, Macro Step Gate, Macro Toggle, Macro Trigger, Macro XY

**Prediction (8 + 1 experiment):** Drift, Moves, Predictive Coloring, Predictive Modulator, Predictive Notes, Predictive Quantize, Predictive Rhythm, Predictive Velocity

### 3.3 Broken or weakly tested

**How nodes are tested:** self-tests in `src/app/selftest/` (56 files), audits for effects, images, geometry, notes, synths, modulators and compositing, sweeps (audio parameters, bypass, teardown, revision, textures), `scripts/node_census.py`, chain fuzz, `tools/crawl`, `tools/hunt`, `docs/quality/SCOREBOARD.md`.

| Node or area | Finding | Source |
|---|---|---|
| Generate Samples | compatibility gate fails on Linux CI | CI run 46851160364 |
| Cycle Shaper | alias level misses its gate (-90 dB vs -105 dB) | `known-test-failures.txt` |
| Fluid | divergence above its bound after projection | same (`COMPAUDIT`) |
| Audio parameter sweep | 457 rows are accepted as expected "no audible change"; most in VMPC (149), MPC (65), Wavetable (55), Generate Samples (20), Granular (16) | `audio-param-sweep-expected.txt` |
| Instance on Points | 10k instances: 3.1 ms vs 1.3 ms target | `SCOREBOARD.md` |
| Projector output | frame timing misses in the heavy benchmark | same |
| Predictive bind test | prints nothing in some build trees | `known-test-failures.txt` |
| Audio lifecycle / recovery on Linux | flaky | `known-test-failures-linux.txt` |
| Hardware nodes (cameras, MIDI, NDI, Syphon, audio in) | cannot be exercised on CI runners | hosted runners |
| GPU-dependent behaviour | CI macOS runner has no GPU | CI setup |

- By name or class, only **Field Modulator** is never referenced by any test or fixture found. This is a weak measure: being mentioned is not the same as being checked.
- `docs/nodes/node_param_audit.md` is **stale**: it covers 228 types, against 405 now.
- No node was found that is plainly broken at spawn; nothing was run locally to confirm.

## 4. UI and design system

| Layer | What | Path |
|---|---|---|
| Source of truth | tokens (space, radius, type, motion, sizes, alpha ...) in layers base → role → component | `src/app/ui/design/tokens.json`, `surfaces.json` |
| Generated code | never hand-edited | `Tokens.gen.h` via `tools/design/build_tokens.py` |
| Kit | about 55 shared parts (fields, chips, rows, cards, popups, wires, perf/desk/layer parts) | `src/app/ui/design/components/` |
| Helpers | colour, layout, type, animation, interaction, density, keymap, glyphs | `src/app/ui/design/*.h` |
| Gallery | one place to see parts | `UiGallery.cpp` |
| Gates | counts may only go down; key and menu rules | `tools/design/{ratchet.py,keys_gate.py,menu_grounding.py,panel_contract.py}`, CI job "Design ratchet" |
| Picture goldens | macOS only so far; informational in CI | `tests/ui-golden/macos`, `tools/design/golden.py` |
| Brand (site, films, social) | | `docs/brand/` |

**Where it stands** (`docs/plans/one-kit/README.md`, `tools/design/ratchet.json`; branch `ui/one-kit` is fully merged):

| Item | Then → now |
|---|---|
| Raw sliders, text inputs, colour pickers | 29 / 20 / 6 → 0 |
| Literal colours, font scales, roundings | 0 |
| Hand-drawn chrome | 443 shapes / 138 text → 4 / 2 (in unused mixer insert code) |
| Disabled-state calls | 166 raw → shared helper |
| Still open: other raw widget calls | 57 (menu bar 10, Arrange 12, Mod Matrix 7, popups 6, ...) |
| Still open: style colour / style var pushes | 56 / 16 |
| Still open: other lint counts | cursors 59, child windows 54, int sizes 36, timings 38, key checks 23, key wrappers 229 |

- Left to do: Windows and Linux goldens; delete or restore the unused mixer insert chips (owner's call, noted in the tracker).
- Visible layout flags: see section 2.1, plus transport buttons overlapping on the home screen (`tools/crawl/baseline.tsv`).

## 5. Research

Rules and template: [research/RESEARCH_STANDARD.md](research/RESEARCH_STANDARD.md). Published studies are listed in [research/README.md](research/README.md).

## 6. Other core technologies

### 6.1 Field (own small language)
- One idea: a **kernel** runs once per element of a domain (pixel, sample, point, frame, graph).
- Compiler: lexer → parser → typed IR → backends (bytecode VM, GLSL, MSL) with rate planning and alias analysis: `src/core/field/` (about 70 files).
- Host nodes: Field Synth, Effect, Modifier, Primitive, Pixel, Notes, Modulator, Graph (hidden from the menu).
- Docs: `docs/field/MANUAL.md`, `docs/nodes/SCRIPTING_NODE_SPECIFICATION.md`, `field-*` skills; box editor in `FieldPatcherPanel`.
- Status: built and in release use; the research in section 5 sits on it.

### 6.2 Prediction Engine
- Nodes on green cables that learn how the user moves parameters and continue it: capture → running statistics → low-dimensional motion model → noisy simulation per frame → write-back.
- Doc: `docs/engine/PREDICTIVE_ENGINE_GUIDE.md` (it states itself that roughly 65% is real data and 35% is presentation).
- Status: shipped as the Prediction node category.

### 6.3 Others
| Technology | One line | Path |
|---|---|---|
| Agent surface | CLI, RPC, MCP, agent chat inside the app, patch grammar, node finder | `src/core/{InfiniteCli.cpp,chat/}`, `src/app/graph/Rpc.cpp`, `tools/mcp` |
| Sketch / Sketch 3D | JavaScript drawing nodes | `src/core/sketch` |
| On-device ML | select, inpaint, colorize, line art, matting, object and pose detect, OCR, upscale | `src/core/ml` |
| Tracking | face, hand, pose via ONNX Runtime, shipped as optional packs | `src/core/tracking`, `src/core/Extensions` |
| Terminal | built-in terminal emulator | `src/core/term` |
| Headless rendering | patch → frame or movie from the command line | `src/core/HeadlessJob` |
| Website and services | site, samples studio, workers, analytics | `website/`, `docs/project/STACK.md` |
| Quality system | metrics registry and scoreboard | `docs/quality/`, `tools/quality` |

## 7. What stands out

| # | Finding |
|---|---|
| 1 | `main` does not compile with CI's clang (fixed on `bugfix/ci-green-dec02`, unmerged) |
| 2 | On the newest Linux CI run read, the 2D self-test and the sample compatibility gate fail |
| 3 | Two core documents are out of date: [ARCHITECTURE.md](../ARCHITECTURE.md), [node_param_audit.md](nodes/node_param_audit.md) |
| 4 | Code comments still point to plan files removed in the housekeeping commit `edd35525` |
| 5 | The real-time engine's status page and its run log disagree |

## Not covered

- No local build, run or screenshot, so UI behaviour and speed are not independently checked.
- Website pages were not studied.
