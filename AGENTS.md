# Infinite AI Agent Instructions & Skills Index

**Start every session by reading `docs/project/DECISIONS.md` (the owner's standing decisions), then follow `infinite-lifecycle` (the process) in every decision, including when the owner is away.**

**Two laptops:** run `hostname -s` to know which laptop you are. The Pro (`Namans-MacBook-Pro-366`) is Primary: only it merges `main` and pushes `origin`. The Air (`Namans-MacBook-Air`) is Secondary + Marketing: it works in its own worktree on `air/<slug>` branches, commits, and stops. Rules: `docs/plans/two-laptops/README.md`.

This repository contains dedicated skills and runbooks in `.claude/skills/<name>/SKILL.md` (also symlinked to `.agents/skills/`).
Whenever working on tasks in this repository, **you must consult and follow the relevant skill document before taking action**.

One owner per topic: if two files seem to disagree, the skill named in this table wins over memory notes, plan docs and other skills.

---

## Skills Catalog

| Skill | Category | Purpose |
|---|---|---|
| `field-language` | Field | Field syntax, domains, reserved words, the wrong/right table |
| `field-compiler` | Field | Lexer/AST/IR pipeline, backends, domain inference |
| `field-domains` | Field | Domain transfer operators (reduce/map/broadcast/resample/downsample) |
| `field-integration` | Field | Wiring a Field node into Infinite (`INode`, `ParamRef`, save/load) |
| `field-realtime` | Field | Realtime constraints for Field execution |
| `field-state` | Field | State/delay semantics in Field |
| `field-testing` | Field | Testing Field changes (corpus at `tests/field/corpus.txt`) |
| `field-pixel-presets` | Field | Writing Field Pixel presets that look right first time |
| `field-modifier-presets` | Field | Writing Field Modifier (geometry) presets |
| `field-coder` | Field | The local coding model: engine, CLI, server and MCP tools for Field, Sketch, GLSL and `.inf` |
| `new-audio-node` | New node | Adding an audio/note/synth node |
| `new-compositing-node` | New node | Adding a compositing node |
| `new-effect-node` | New node | Adding an Effects/Color node (FilterDef pattern) |
| `new-geometry-node` | New node | Adding a 3D/geometry node |
| `new-modulator-node` | New node | Adding a modulator node |
| `new-source-node` | New node | Adding a source node |
| `new-utility-node` | New node | Adding a utility node |
| `audio-node-sweep` | Sweep | Param round-trip + teardown invariants for audio nodes |
| `audio-pipeline-sweep` | Sweep | DSP correctness, param delivery, device loss, PDC |
| `av-sync-sweep` | Sweep | Audio/video sync in exported movies |
| `cable-logic-sweep` | Sweep | Connection rules - what can patch into what |
| `compositing-pipeline-sweep` | Sweep | 2D pipeline cook/bypass/cache correctness |
| `data-accuracy-sweep` | Sweep | Data corruption along patch chains |
| `geometry-transform-sweep` | Sweep | Transform propagation for geometry nodes |
| `modulation-sweep` | Sweep | Modulation sources/destinations/bindings end to end |
| `node-ui-sweep` | Sweep | Node UI regression sweep |
| (no skill) `tools/design/keys_gate.py` | Sweep | Keyboard shortcuts checks; replaces the retired `shortcuts-sweep` skill (commit B1) |
| `output-projection-sweep` | Sweep | Output/projection node checks |
| `panels-sweep` | Sweep | Panels subsystem checks |
| `rate-analysis-sweep` | Sweep | Sample/frame rate analysis |
| `render-pipeline-sweep` | Sweep | Render pipeline checks |
| `audio-node-ui` | UI | Layout/widget grammar for audio node UI |
| `node-ui-pillars` | UI | Symmetry/contrast rules for all node UI (load before any node UI edit) |
| `infinite-design-system` | UI | How every element looks/moves: tokens, components, icons, motion, CI ratchet (load before any style/icon/chrome change) |
| `node-param-audit` | Params | Which controls are modulatable (ParamRef inventory) |
| `param-truth-audit` | Params | Does the DSP do what the control's range/gate/label claims |
| `rhythmic-quantization-standard` | Timing | Standardized rhythmic divisions & quantize table |
| `timeline-arrangement-architecture` | Architecture | How the Timeline/Arrangement actually works; read before touching `src/arrange/` |
| `codebase-lenses` | Process | Split a request into seven concern lenses; decides which skills to load |
| `codebase-navigation` | Process | How to search this codebase completely; living map of wiring hotspots |
| `bug-blast-radius` | Process | The 9-question impact analysis before fixing any bug (sole owner of the 9 questions) |
| `infinite-patch-authoring` | Process | Write, validate, explain and render `.inf` patches headless; node facts are generated (`tools/gen-patch-skill.py`) |
| `quality-system` | Process | One registry, row format, gate and scoreboard for audits, re-survey, benches and checks (`docs/quality/`) |
| `tool-first` | Process | Write a script/tool instead of by-hand work; inventory of existing tools in `tools/` and `scripts/` |
| `docs-screenshots` | Release | One command: shoot every node/panel/dialog and rebuild the three manual PDFs in the brand style |
| `write-fix-brief` | Process | Turn a bug report / findings / idea into a verified implementation prompt |
| `invariant-interaction-audit` | Process | Before shipping any guarantee: can a sibling control or call site undo it |
| `infinite-code-review` | Process | Review code against Infinite's four standards |
| `production-safety` | Process | Audit audio/3D/visual changes for real artist workflows, lifecycle safety, and zero-shortcut verification (`SAFETY.md`) |
| `prior-art-scout` | Process | Search peer repos and public fixes for platform/audio/packaging problems |
| `infinite-lifecycle` | Process | The map: product/build/rule loops, 12 stages + gates, lanes with done checks, who decides, rule precedence |
| `research-standard` | Process | Research studies: pre-registered hypotheses, proofs, reproducible artifacts, publishing |
| `git-branch-workflow` | Process | Branch-per-feature workflow for this repo |
| `windows-parity` | Platform | Writing Windows-safe code from macOS |
| `linux-parity` | Platform | Writing Linux-safe code; the container+Xvfb rig |
| `pillar-parity-audit` | Platform | Cross-platform feature coverage audit |
| `plugin-host-hardening` | Platform | Plugin host robustness |
| `build-discipline` | Process | Before ANY build: ibuild gate, -j from RAM, one build at a time, dev/ASan/release/Linux modes, semi-builds (8 GB Mac hangs otherwise) |
| `run-infinite-hygiene` | Release | Build/test/self-test harness; owns the "Efficient routes" table |
| `ci-preflight` | Release | Run what CI runs before pushing, classify a red run from a catalog, gate releases on a green run for the exact commit |
| `ci-failure-triage` | Release | Read a failed CI run once, name the cause, fix every candidate in one push (owns the CL.exe crash recipe) |
| `release-bughunt` | Release | The pre-release bug hunt: categories A-L, severities, entry/exit criteria, gate runner |
| `patch-variation` | Release | Mutate real user patches headless to find crashes, hangs, NaN and non-determinism |
| `ship-infinite` | Release | Full release/build/publish workflow |
| `release-notes-audit` | Release | Verify release notes match actual code |

## Agents (`.claude/agents/`)

Starting one needs the owner's yes. Without it, do the step yourself by following the agent's file.

| Agent | When |
|---|---|
| `triage` | First, for any new ask: classify, lens map, branch, route to `write-fix-brief` |
| `infinite-planner` | After triage, before any edit, for non-trivial work |
| `cartographer` | "How does X work end to end" deep reads |
| `prior-art-scout` | Root cause outside Infinite's code; platform/hosting/packaging work (runs the `prior-art-scout` skill) |
| `verify-gate` | Advisory pre-merge: runs every sweep the diff touches |

---

## Core Invariants & Rules

1. **Clean Room / Licensing**: Infinite is MIT licensed. Owner decision (2026-11-15): open-source code of any licence, GPL/AGPL included, may be opened and read to understand how a technique works (this includes the daily perf hunt, `docs/release/auto-perfhunt/`). Never copy, paste or transcribe any of it: describe the behaviour in your own words in notes first, close the source, then write the code fresh in Infinite's style. Keep clones outside the repo (`~/Infinite/perfhunt-state/ref/` or `~/blender-ref`, delete when finished). Permissive code (MIT/BSD/ISC/Apache-2.0/zlib) may be ported only with its licence notice kept. `prior-art-scout` still reads discussions, not source, by default. Citing open academic papers is always permitted. (Earlier rule banned GPL source except Blender; superseded.)
2. **Syntax Rules**: Bare names, no sigils (e.g. `P.y += bass * 2`, never `@P.y += bass * 2`).
3. **Three platforms**: every `Platform::` function has macOS, Windows and Linux sides (`windows-parity`, `linux-parity`).
4. **Brand book**: anything on a brand surface (website, films, thumbnails, social, docs) follows `docs/brand/BRAND.md`; values come from `docs/brand/brand.json`, visual version `docs/brand/brand-book.html` (rebuild with `python3 tools/brand/build_brand_book.py`); every brand file is made by a tool in `tools/brand/` (table at the top of BRAND.md), and `tools/brand/brand_lint.py` checks a surface before it ships. The app's own UI follows `infinite-design-system`. If they disagree on a brand surface, the brand book wins.
5. **Execution Rule**: Before making changes or running procedures related to any category above, always view and execute against the corresponding skill file.
6. **Production & Artist Workflow Safety (`SAFETY.md`)**: Every optimization, DSP kernel edit, or engine change must pass the `production-safety` audit and `SAFETY.md` pre-merge gate (no cached raw pointers to `std::vector::data()`, no cross-instance mutable `static`/`thread_local` state, no frozen automation/bypass glitches, ASan+UBSan clean).
