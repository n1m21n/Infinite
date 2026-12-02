# Agents and skills

Agent rules: [AGENTS.md](../../AGENTS.md), [CLAUDE.md](../../CLAUDE.md). Status: [STATE.md](../STATE.md#agents-and-skills).

## Skills for working on this repository

They live in `.claude/skills/`, where Claude Code expects them.

| Skill | Use |
|---|---|
| [audio-node-sweep](../../.claude/skills/audio-node-sweep/SKILL.md) | Sweep every audio/note node for param save/load, audio-thread delivery and mid-playback delete safety |
| [audio-node-ui](../../.claude/skills/audio-node-ui/SKILL.md) | Layout, widgets and visualizers for audio/note node bodies (knobs, meters, scopes, step grids) |
| [audio-pipeline-sweep](../../.claude/skills/audio-pipeline-sweep/SKILL.md) | Audio pipeline regression sweep (DSP, param delivery, PDC, device loss, transport) |
| [av-sync-sweep](../../.claude/skills/av-sync-sweep/SKILL.md) | Exported-movie audio/video sync sweep (drift, dropped frames, missing audio) |
| [bug-blast-radius](../../.claude/skills/bug-blast-radius/SKILL.md) | The nine-question impact analysis |
| [build-discipline](../../.claude/skills/build-discipline/SKILL.md) | When, why and how to build Infinite on the 8 GB M2 without hanging it: build gate, -j sizing, dev/ASan/release/Linux (OrbStack) modes, semi-builds, concurrent sessions |
| [cable-logic-sweep](../../.claude/skills/cable-logic-sweep/SKILL.md) | Connection rules: what can patch into what, and why a cable is refused |
| [ci-failure-triage](../../.claude/skills/ci-failure-triage/SKILL.md) | Diagnose a failed GitHub Actions run (Windows MSVC crash, Linux clang/sanitizer, link errors) from the logs in one pass, and fix every candidate at once instead of one CI round-trip at a time |
| [ci-preflight](../../.claude/skills/ci-preflight/SKILL.md) | Run the checks CI will run before pushing, name any CI failure from a catalog, and gate releases on a green run for the exact commit |
| [codebase-lenses](../../.claude/skills/codebase-lenses/SKILL.md) | Split a request into seven concern lenses to decide which skills it needs |
| [codebase-navigation](../../.claude/skills/codebase-navigation/SKILL.md) | How to search Infinite completely: every implementer, registration site and platform path, plus the hotspot map |
| [compositing-pipeline-sweep](../../.claude/skills/compositing-pipeline-sweep/SKILL.md) | 2D pipeline regression sweep (textures, bypass, cook memo, alpha, caching) |
| [data-accuracy-sweep](../../.claude/skills/data-accuracy-sweep/SKILL.md) | Find data corruption along a patch chain (copy/paste, save/load, stale caches, bypass) |
| [docs-screenshots](../../.claude/skills/docs-screenshots/SKILL.md) | Refresh the Node Reference Manual, Field Language Manual and Headless User Guide with fresh screenshots of every node, panel, dialog and dropdown, and rebuild their PDFs in the brand style |
| [field-compiler](../../.claude/skills/field-compiler/SKILL.md) | Field lexer/AST/IR, domain inference and the VM/GLSL/sample backends |
| [field-domains](../../.claude/skills/field-domains/SKILL.md) | Field domain transfer operators (reduce, map, broadcast, resample, downsample) |
| [field-integration](../../.claude/skills/field-integration/SKILL.md) | Wiring a Field node into Infinite (INode, ParamRef, mailbox, save/load, undo) |
| [field-language](../../.claude/skills/field-language/SKILL.md) | Field syntax/semantics contract: domains, inferred rates, bare names, attrib/param/state, the wrong/right table |
| [field-modifier-presets](../../.claude/skills/field-modifier-presets/SKILL.md) | Writing Field Modifier (geometry) presets: reserved P/N/Cd, mutation ordering, declared outputs |
| [field-pixel-presets](../../.claude/skills/field-pixel-presets/SKILL.md) | Writing Field Pixel presets: reserved names, aspect correction, the SDF falloff trap |
| [field-realtime](../../.claude/skills/field-realtime/SKILL.md) | Field real-time safety checklist and branching/GPU cost model |
| [field-state](../../.claude/skills/field-state/SKILL.md) | Field `state` cells: delay semantics, reset on seek/loop, serialization, hot-reload |
| [field-testing](../../.claude/skills/field-testing/SKILL.md) | Proving a Field change didn't regress (tests/field/corpus.txt golden harness) |
| [geometry-transform-sweep](../../.claude/skills/geometry-transform-sweep/SKILL.md) | Sweep geometry consumers for transform, Mapping, revision and Instances propagation |
| [git-branch-workflow](../../.claude/skills/git-branch-workflow/SKILL.md) | Branch-per-feature: feature/ or bugfix/ off main, commit per step, merge straight back (no PR) |
| [infinite-code-review](../../.claude/skills/infinite-code-review/SKILL.md) | Review code against Infinite's four standards (accuracy, experimentality, instrument-grade design, real-time quality) |
| [infinite-design-system](../../.claude/skills/infinite-design-system/SKILL.md) | How every Infinite UI element looks, moves and responds: tokens.json, role tokens, components/, Infinite Glyphs, UiAnim, the CI ratchet and goldens |
| [infinite-lifecycle](../../.claude/skills/infinite-lifecycle/SKILL.md) | The process the owner and every agent follow on Infinite: three loops (quality, build, rule), 12 build stages with gates, lanes with a done check each (code and non-code), who decides what when the owner is away, and which rule wins |
| [infinite-patch-authoring](../../.claude/skills/infinite-patch-authoring/SKILL.md) | Write, check and render Infinite .inf patch files headless |
| [invariant-interaction-audit](../../.claude/skills/invariant-interaction-audit/SKILL.md) | When a fix establishes a guarantee, check every later control or call site that could undo it |
| [linux-parity](../../.claude/skills/linux-parity/SKILL.md) | Writing Linux-safe code: three-sided Platform:: rule, the container+Xvfb rig, Linux traps |
| [modulation-sweep](../../.claude/skills/modulation-sweep/SKILL.md) | End-to-end modulation sweep: sources, ParamRef destinations, bindings |
| [new-audio-node](../../.claude/skills/new-audio-node/SKILL.md) | Procedure for adding an audio, note or synth node |
| [new-compositing-node](../../.claude/skills/new-compositing-node/SKILL.md) | Procedure for adding a multi-input or frame-persistent image node (Blend, Feedback, Trails) |
| [new-effect-node](../../.claude/skills/new-effect-node/SKILL.md) | Procedure for adding an Effects/Color node (FilterDef pattern) |
| [new-geometry-node](../../.claude/skills/new-geometry-node/SKILL.md) | Procedure for adding a 3D node (IGeometrySource) |
| [new-modulator-node](../../.claude/skills/new-modulator-node/SKILL.md) | Procedure for adding a modulator/macro node (IModulator) |
| [new-source-node](../../.claude/skills/new-source-node/SKILL.md) | Procedure for adding a Source node (procedural, file, live device) |
| [new-utility-node](../../.claude/skills/new-utility-node/SKILL.md) | Procedure for adding a Utility/IO node (Output, Syphon/Spout, Projection, OSC, Video In) |
| [node-param-audit](../../.claude/skills/node-param-audit/SKILL.md) | Regenerate docs/nodes/node_param_audit.md (which controls are modulatable) |
| [node-ui-pillars](../../.claude/skills/node-ui-pillars/SKILL.md) | Non-negotiable node-body UI rules (knob grid, mod-dot, `mix` slot, contrast) |
| [node-ui-sweep](../../.claude/skills/node-ui-sweep/SKILL.md) | Node UI/UX regression sweep (pins, cables, drag, groups, undo, copy/paste) |
| [output-projection-sweep](../../.claude/skills/output-projection-sweep/SKILL.md) | Sweep everything leaving the window: Syphon/Spout, Projection, Output, projector windows |
| [panels-sweep](../../.claude/skills/panels-sweep/SKILL.md) | Docked-panel sweep: modulation and performance matrices, browser, viewport cards |
| [param-truth-audit](../../.claude/skills/param-truth-audit/SKILL.md) | Check the DSP does what the control claims (range, disabled gates, mailbox reads) |
| [patch-variation](../../.claude/skills/patch-variation/SKILL.md) | Mutate real user patches (parameter nudges and extremes, odd sizes / sample rates / tempos, a node bypassed or deleted, a cable removed) through the headless engine and find what crashes, hangs, goes NaN or stops being deterministic |
| [pillar-parity-audit](../../.claude/skills/pillar-parity-audit/SKILL.md) | Pillar-by-pillar cross-platform coverage audit with machine evidence per OS. Use for \"does X work on every OS\", \"what are we not testing\", or \"audit the whole app\" |
| [plugin-host-hardening](../../.claude/skills/plugin-host-hardening/SKILL.md) | Diagnose third-party VST3/AU plugins crashing, hanging or silencing Infinite |
| [prior-art-scout](../../.claude/skills/prior-art-scout/SKILL.md) | Find public fixes (peer repos, GitHub, forums) for bugs, platform quirks and packaging; copyleft is discussions-only |
| [quality-system](../../.claude/skills/quality-system/SKILL.md) | One registry, row format, gate and scoreboard for every measurement of Infinite: node audits, re-survey probes, the benchmark suite and driver checks |
| [rate-analysis-sweep](../../.claude/skills/rate-analysis-sweep/SKILL.md) | Measure and gate frame and audio rate (limiter, idle caching, xruns) |
| [release-bughunt](../../.claude/skills/release-bughunt/SKILL.md) | The standing pre-release bug-hunt protocol for every Infinite release - categories A-L, severity S0-S4, entry/exit criteria, findings tracker and the serial gate runner |
| [release-notes-audit](../../.claude/skills/release-notes-audit/SKILL.md) | Check GitHub release notes against the code at each tag |
| [render-pipeline-sweep](../../.claude/skills/render-pipeline-sweep/SKILL.md) | 3D pipeline sweep from source mesh to Render 3D (instancing, materials, lights, sim) |
| [research-standard](../../.claude/skills/research-standard/SKILL.md) | Formalize Infinite research, mathematical proofs, reproducible artifacts, and dual Web/DAFx publishing |
| [rhythmic-quantization-standard](../../.claude/skills/rhythmic-quantization-standard/SKILL.md) | Canonical tempo-sync/quantize divisions from src/audio/MusicTime.h |
| [run-infinite-hygiene](../../.claude/skills/run-infinite-hygiene/SKILL.md) | Build, launch and drive Infinite's self-test harness, plus the A/B and gate routes |
| [ship-infinite](../../.claude/skills/ship-infinite/SKILL.md) | Full release: verify, tag with curated notes, build the DMG, pull CI Windows/Linux builds, publish the Release and Pages site |
| [timeline-arrangement-architecture](../../.claude/skills/timeline-arrangement-architecture/SKILL.md) | Map of the Timeline/Arrangement system (clips, lanes, playback, stretch) |
| [tool-first](../../.claude/skills/tool-first/SKILL.md) | Write a script or tool instead of doing repetitive, by-hand or by-eye work - and reuse the ones Infinite already has (headless CLI, RPC, census, audits, render/determinism checks) |
| [windows-parity](../../.claude/skills/windows-parity/SKILL.md) | Writing Windows-safe code from macOS: no `_WIN32` in nodes, three-sided Platform:: rule, Windows traps |
| [write-fix-brief](../../.claude/skills/write-fix-brief/SKILL.md) | Turn a bug report, findings, screenshot or idea into a verified, file/line-precise implementation prompt |

## Skills shipped inside the app

Built into the app by `tools/gen-agent-docs.py` and `tools/gen-patch-skill.py`.

| Skill |
|---|
| [expression-globals](../ai-skills/expression-globals/SKILL.md) |
| [field-language](../ai-skills/field-language/SKILL.md) |
| [film-craft](../ai-skills/film-craft/SKILL.md) |
| [live-session](../ai-skills/live-session/SKILL.md) |
| [map](../ai-skills/map/SKILL.md) |
| [sound-craft](../ai-skills/sound-craft/SKILL.md) |
| [visual-craft](../ai-skills/visual-craft/SKILL.md) |
| [patch authoring](../ai-skills/infinite-patch-authoring.md) |

## Agent surface

CLI, RPC, MCP and in-app chat: `src/core/InfiniteCli.cpp`, `src/core/chat/`, `src/app/graph/Rpc.cpp`, `tools/mcp`. Chat panel: [panels/CHAT.md](../panels/CHAT.md). Early chat design: [chat/](chat/).
