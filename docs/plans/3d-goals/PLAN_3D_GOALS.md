# PLAN: a deep API for all of Infinite, and three 3D goals

Written 2026-12-22. Plan only: no engine code was changed. It is meant to be read on its own by the session
that builds it.

Aim: Infinite's 3D as good as Blender where Blender is strong, and clearly ahead where Blender is slow, baked or
manual. "Generations ahead" cannot be measured, so each goal below has a number or a visible test instead.

**The point of the whole plan:** Infinite is the owner's own engine for 2D, 3D, sound and time. The node canvas
and panels are the friendly front door for people. Agents get a second door into the same engine that reaches
everything, with no window. G0 is therefore the base goal, and G1 to G3 are built on it.

## 1. Goals

| # | Goal | The test against Blender | Numbers to pass (on the M2, 8 GB) | Where Infinite is today |
|---|---|---|---|---|
| G0 | A deep API for the whole of Infinite: every part reachable, readable, testable and explainable by an agent, with no window | The same jobs given to one agent twice: Blender headless with Python, and Infinite | Coverage 100 % of user actions. Agent passes 90 % of jobs, with fewer calls and less time than with Blender. Warm edit and re-look 1 s or less. Finds the cause of 16 of 20 broken patches | Headless render, an `infinite` command, live RPC and two MCP servers exist. Not one complete surface |
| G1 | Characters that move by their own muscles. No motion capture, no video, no keyframes | Same ground (flat, 10 degree slope, stairs, one push). Blender: a looped walk cycle on a rig. Infinite: the muscle walker. Show side by side | Walks 30 s without falling on all four. Planted foot slides 1 cm or less per step. Knee and hip angle curves inside published human walking ranges. Control and physics 1 ms or less per character per frame | Armature node, glTF skin, IK. No muscles, no walking |
| G2 | Landscapes and plants that look grown, not stamped | Same size terrain: Blender noise terrain against Infinite eroded terrain, both rendered in Cycles. Same forest scene rendered live and in Cycles | 1024 x 1024 terrain in 2 s or less. Under 0.1 % of cells are dead pits. Rivers branch (flow map). Forest of 1,600 trees at 33 ms a frame, live, 1080p. Live FLIP 0.15 or less against Cycles | L-System node, Instance on Points, Ocean. No terrain or erosion node. Forest of 1,601 trees: 637 ms a frame live |
| G3 | Bounce light that changes when the scene changes, with no bake | Switch a lamp off, open a door, move a red wall. EEVEE's light probe volumes keep the old light until baked again. Infinite must follow | 95 % of the settled value within 0.5 s. FLIP 0.15 or less against Cycles after 1 s. No frozen ghost light. 30 fps at 1080p | Live engine has one bounce plus history. Raster has a probe grid that waits for the scene to hold still |

FLIP is an image difference score (0 = same picture). The engine already uses it
(`tools/blender-ab/`).

**Not in this plan:** smoke, fire, wind, liquid and granular sims. They are being built separately
(`docs/plans/sim-10x/`). This plan only reads a wind field once one exists.

## 2. Read this before building

| Fact | Detail |
|---|---|
| Base | `docs/plans/realtime-engine/` and the engine on branch `feature/engine-10x-main` (not in `main` on 2026-12-22). `feature/sim-10x` is already merged into `main` |
| Which branch to start from | G3 changes engine code, so start from `main` after the engine branch is merged, or from that branch. Ask the owner which |
| Repo rules | `AGENTS.md`, `docs/project/DECISIONS.md`, the skill for each area. New nodes, panels and modes need the owner's yes. The ones named here are decided (section 9) |
| Licences | Infinite is MIT. Any open code may be read; copyleft code is never copied or translated. MIT, BSD, Apache 2.0 and zlib code may be ported with its notice |
| Three platforms | Metal work needs a fallback or a clear "not on this platform" for Windows and Linux |
| Determinism | The same patch gives the same frames. Sims use a fixed time step and a state cache (`src/nodes/SimCache.h`) |
| Machine | M2, 8 GB shared memory. One build or one heavy job at a time |

## 3. G0: the deep API for the whole of Infinite

Owner, 2026-12-22: every part of Infinite gets a deep API, much deeper than Blender's: 2D, 3D, nodes, piano
roll, Session, Timeline, edit mode, compositing and everything else. The design choices below were delegated to
the agent writing this plan.

```
   PEOPLE                                      AGENTS AND SCRIPTS
   canvas, panels, views, keys                 CLI, MCP, script host, Python client
             \                                        /
              ONE COMMAND LAYER   (every action, declared once)
                              |
              ONE OBJECT TREE     (every thing has a path, a type and a lasting id)
                              |
              ONE ENGINE          (graph, 2D, 3D, sound, time, render)
                              |
                  the app   or   a warm session with no window
```

**The one rule:** the window has no private powers. A button, a key, a drag and an agent all run the same
command. A feature is not finished until it is in the tree, has its commands and has a test.

### 3.1 What an agent actually needs

Written from the side of the thing that will use it. These are working needs, and each one is a requirement.

| Need | Why it matters to an agent | Requirement |
|---|---|---|
| Learn in small pieces | Reading everything costs memory that the task needs | A short index first, then ask for one area or one command. Search by plain words |
| Never guess | A wrong guess costs a whole round trip | Every argument typed, with range, unit, default and an example |
| Small answers | Big dumps hide the one fact that matters | Ask for only the fields wanted; lists come in pages; "what changed since" |
| Try safely | Fear of breaking the patch makes an agent timid and slow | Dry run, checkpoint, branch, undo of any one change |
| See the result | "It ran" is not "it works" | Pictures, sound numbers, measurements and checks in the same call |
| Ask why | Most time goes into finding the cause | `why` commands that trace black, silent, frozen, slow or wrong |
| Fewer round trips | A loop of 500 calls is slow and fragile | Run a small script inside the engine |
| Same answer twice | Without it, an agent cannot check its own work | Deterministic results; say clearly where something is not |
| Honest limits | A silent no-op is the worst answer | "Cannot do that here, because..." with what to do instead |

### 3.2 Where Infinite is today (read from the repo, not run)

| Piece | State |
|---|---|
| One door for agent calls | `HandleRpcCommand` in `src/app/graph/Rpc.cpp`: window RPC, headless `--edit`, batches and the Terminal go through it. Keep it |
| Command dispatch | If/else chains over `Rpc.cpp`, `RpcApp.cpp`, `RpcTerminal.cpp`, `RpcTimeline.cpp` (about 4,300 lines). No single machine-readable list of commands with argument types was found |
| Node knowledge | `--describe` lists node types, controls, inputs, outputs. Controls are declared as table rows (`params::Row`): the pattern to copy for commands |
| `infinite` command | Verbs for graph, patch, Timeline, Session, notes, Performance Matrix, code, panels, settings. Batch is one undo step. Coded errors and exit codes |
| 2D View | A `view2d` call with operations for layers, masks, selection, brush, fill, gradient, path, style, effects, undo. Much of that logic sits in panel files |
| Script engine | QuickJS (quickjs-ng) is already built in for Sketch, without file or network access |
| Named keyboard actions | About 160 in `src/app/ui/design/Keymap.h`: a ready checklist of things that must have commands |
| UI code | About 90,000 lines under `src/app/panels/`. Behaviour that lives only there is the main obstacle |
| Headless | `--validate`, `--explain`, `--frame`, `--render`, `--edit`, `--audio-summary`. Needs a graphics driver and a hidden window; Linux needs a virtual display |
| Warm session | `--frame --batch --serve` only, for stills |
| MCP | An npm server (12 tools, mostly render and check) and a Python one (14). Neither is the whole app |
| Not reachable with no window | Mouse selection of mesh elements, sculpt strokes, 3D View scene items and gizmos |
| Tests | `tools/ai-engine/task_bench.py`, `edit_fuzz.py`, the Agent bench workflow, `tools/agent-surface/check_surface.py` |

### 3.3 Five levels, so "five generations ahead" can be tested

| Level | Name | What it means | Passes when |
|---|---|---|---|
| 1 | Commands | Every user action is a command | Coverage 100 % of the action list, both ways: every button has a command, every command works headless or says why not |
| 2 | Typed | One registry generates CLI, RPC, MCP, help, docs and client libraries | A new command appears everywhere with no extra code; every command has a schema and a test |
| 3 | Object tree | Everything can be read and written by path, with lasting ids, in transactions, with change events | Any saved value in a patch can be read, set and watched; save and reload keeps every id |
| 4 | Explains itself | `why`, measurements, checks, cost estimates | 20 broken patches: the agent finds the cause in 3 calls or fewer on 16 of them |
| 5 | Goals | State what must be true; try variants, compare, keep the best, prove it | "Make the kick hit with the flash", "no object floating": pass or fail with evidence |

Blender's `bpy` already gives a deep object model, operators and headless runs. Unreal has Python editor
scripting and remote control. (Both from general knowledge; A0 checks the Blender side by running it.) Levels 1
to 3 are about matching them with a cleaner design. Levels 4 and 5 are where Infinite can be clearly ahead.

### 3.4 The shape of the API

**Object tree.** One address form for everything, for example:

```
/graph/nodes/<id>/controls/radius
/timeline/tracks/<id>/clips/<id>/notes/<id>/pitch
/session/scenes/<id>/slots/<id>
/view2d/docs/<id>/layers/<id>/mask
/scene3d/objects/<id>/transform
/geometry/<id>/faces?where=normal.y>0.9
/mixer/strips/<id>/sends/<id>
```

**The same few verbs everywhere:** `find`, `get`, `set`, `add`, `remove`, `move`, `copy`, `link`, `watch`,
`diff`. Special actions (split a clip, inset a face, quantize, merge layers) are named commands on the type that
owns them.

**Every command declares:** name, arguments with types, units and ranges, result shape, errors, whether it
changes anything, undo behaviour, whether it needs hardware or a window, rough cost, and one example that is run
as a test.

**Every answer carries:** `ok`, the data, what changed, warnings, and on failure a code, message, hint and
nearest valid value.

**Around the verbs:**

| Feature | What it does |
|---|---|
| Transaction | Many commands, one undo step, all or nothing |
| Dry run | Shows what would change and what it would cost |
| Checkpoint and branch | Save a state by name, try two ideas, compare, keep one |
| Variants | Render or measure N settings in one call and rank them |
| Events | Subscribe to changes, errors, job progress, transport position |
| Jobs | Long renders and bakes return an id, progress, cancel, and resume |
| Script | QuickJS with the same API as `api.*`, sandboxed, with time and memory limits. A thin Python client outside |
| Record | Anything done by hand in the window can be shown as the commands that did it |
| Selectors | `find` by type, name, tag, value or relation: "lights brighter than 2", "notes above C4" |
| Why | `why.black`, `why.silent`, `why.not_moving`, `why.slow`, `why.this_pixel`, `why.this_sound` |
| Verify | Assertions on picture, sound, geometry and timing that can be saved with the patch |
| Plugins of our own | A new node or command written against the API, without touching the core |

**Safety.** Keep the token on the local socket. A session is read-only, edit, or full. Scripts have no file or
network access unless the person grants a folder. Anything that deletes many things or overwrites a file makes a
checkpoint first. The audio thread is never touched directly; changes go through the existing mailboxes.

### 3.5 Every department, and what "deep" means there

"Today" is a first reading; step A0 measures it.

| Department | Deep means: create, read, change, measure and ask why for | Today |
|---|---|---|
| Nodes and compositing | Every node, control, cable, group; intermediate picture of any node; per-node cost | Strong |
| Modulation, expressions, Field, code | Sources, targets, curves, compile errors, live values over time | Good |
| 2D View | Documents, layers, masks, selections, strokes as data, paths, text runs, effect stack, history steps | Partial |
| 3D scene | Objects, hierarchy, cameras, lights, world, motion paths, picking by name, bounds, contact checks | Weak without the window |
| Edit mode and sculpt | Select elements by rule, every mesh operation, strokes as data, mesh checks | Text ops only; strokes not reachable |
| Materials and textures | Layers, masks, procedural programs, swatch renders | Through nodes |
| Animation, rig, characters | Bones, weights, poses, IK, walker controls, curves | Part |
| Simulation, terrain, plants | Settings, state at any time, caches, measurements | Through nodes |
| Piano roll and notes | Every note with expression, scales, chords, transforms, generators, MIDI in and out | Good |
| Timeline | Tracks, clips, fades, stretch, markers, loop, automation, render any range | Good |
| Session | Scenes, slots, launch rules, quantize, record to Timeline | Good |
| Mixer and routing | Strips, sends, inserts, meters over time, solo, latency | Part |
| Drums and Sample Studio | Kits, lanes, patterns, slices and every per-slice setting | Part |
| Instruments and plugins | Load, parameters with real ranges, presets, state | Part |
| Sound analysis | Loudness, spectrum, onsets, tempo, key, per node or stem | Good start |
| Curve editor, Field patcher | Points, tangents, patch graph | Not checked |
| Performance Matrix, Show Set | Pads, pages, mappings, setlist | Good |
| Render and export | Stills, movies, passes, stems, 3D model export | No 3D model export found |
| Live in and out | OSC, MIDI, Syphon or Spout, NDI, projection mapping | Part |
| Library, files, extensions, settings | Search, import, collect, install, every setting | Good |
| The window itself | Panels, layout, focus, screenshot, what the person has selected | Good |

### 3.6 Build order for G0

| Step | What | Done when | Size |
|---|---|---|---|
| A0 | **Ruler.** Build the full action list from menus, keys (`Keymap.h`), panels, mouse tools and saved fields. Mark coverage. Write 40 jobs across all departments, plus 20 broken patches; run them on Infinite, and the 3D ones on Blender headless | `tools/api/coverage` prints a number per department; baseline scores stored | S |
| A1 | **Registry.** Declare commands once; move the if/else handlers in, one family at a time; old names keep working | RPC, `--edit`, CLI and help are generated | L |
| A2 | **Object tree and ids.** Paths, lasting ids, get, set, find, diff, transactions, events. Saved in the patch without breaking old patches | Level 3 test passes for nodes, then Timeline | L |
| A3 | **Discovery.** `infinite api` index, per-area help, search by plain words, `capabilities` with this machine's limits | An agent given only this finishes the jobs without reading source | S |
| A4 | **Warm session.** `infinite serve`, same protocol as the app, jobs with progress | Warm edit and re-look 1 s or less | M |
| A5 | **One MCP server** with few tools: discover, read, change, run script, see, verify. Not one tool per command, which floods the agent. Python client. Retire the old lists after their tests pass | Both old test sets pass | M |
| A6 | **Move behaviour out of panels**, department by department, so UI and agent call the same function. Start where A0 shows the biggest gap: 3D scene, edit mode, 2D View, Sample Studio | Coverage 100 % for that department; its UI goldens unchanged | L, repeated |
| A7 | **Script host** on QuickJS | A 500-item edit is one call | M |
| A8 | **Why, measure, verify, variants** | Level 4 and 5 tests pass | L |
| A9 | **Engine core apart from the window**, offscreen graphics | A server runs with no screen session; app and server link one library | L |
| A10 | **Stable contract.** Version number, deprecation notes, generated reference, fuzz every command | Fuzzing finds no crash; an old script still runs after a release | M |

**Order:** A0, A1, A3, A4 first; then A2, A5; then A6 and A7 together; then A8, A9, A10.

**Ratchet so it never slides back:** CI fails if coverage drops, if a command has no schema or test, or if a
panel changes data without going through a command.

### 3.7 Added on a second look

| Missing piece | Why it matters | What to build | With step |
|---|---|---|---|
| An agent cannot hear, and reads stills better than motion | "Good" movement and sound must be turned into things it can read | Film strips, motion paths, foot-slide and jitter numbers, spectrograms, beat-to-picture timing | A8 |
| Person and agent editing at once | One must not silently overwrite the other | Change events carry who did it; an edit against a changed value is refused with the new value; the window shows what the agent touched; the person's action wins | A2 |
| Worked examples | Fastest way to learn a small piece | A short tested recipe for each area, returned by `infinite api` next to the commands | A3 |
| What does what in the code | Helps build new nodes and fix bugs without searching | `infinite api where <command or node>` gives the source files and tests, generated from the registry | A1 |
| Lessons learned | Stops the next agent repeating a mistake | Notes attached to a command or node (known limit, common error), kept in the repo and shown with its help | A3 |
| Recovery after a crash | A long job must not be lost | Autosave plus a log of commands that can be replayed; a clear report of the call that failed | A4 |
| Making new things, not only using them | Better nodes and renders need fast trial | A node written in Field or Sketch can be registered, tested, measured and documented through the API, with no rebuild | A7 |
| Looking better, not only working | No check can fully judge taste | A review sheet: the agent offers a few variants, the person picks, the pick is saved as a reference to compare against | A8 |

## 4. What the M2 with 8 GB cannot do

| Limit | How we know | What it means |
|---|---|---|
| No MetalFX denoiser. The denoised upscaler needs GPU family Apple9 (M3 or newer). M2 is Apple8 | Apple's Metal Feature Set Tables, dated 2026-10-23 | We keep our own live denoiser. MetalFX temporal upscaling (no denoise) does work on M2 and is already used |
| No ray tracing hardware. Metal ray tracing runs on M2, but on the shader cores | Same table (ray tracing from Apple6); hardware ray tracing came with M3 | Few rays per pixel, heavy reuse over time |
| Cannot train large muscle-and-reinforcement-learning models | The published systems use big GPUs. One 2026 paper reports 31 GB of GPU memory for one exact muscle-path batch (arXiv 2611.40448, from a search summary) | No 416-muscle whole-body learning. We use a small model and a small search (section 5) |
| Cannot do film-level muscle and skin volume simulation live | Judgment, not measured | Skin bulge is a cheap shape trick driven by muscle activation |
| A dense live forest may stay below 30 fps | Measured: 637 ms a frame today, so about 19x is needed | Stage gates below; if missed, live shows a lighter forest and the settle shows the full one |
| Live light will not equal Cycles | 1 ray against thousands | Cycles stays the judge. The settled picture is what should match it |

**What it can do (estimates, to be measured in the first step of each block):**

| Job | Estimate | Why |
|---|---|---|
| Run a trained muscle network | Far under 0.1 ms per character | About 30,000 weights (around 120 KB) |
| Optimise an 82-number walking controller | Minutes to about an hour | 32 tries x 1,000 rounds of 10 s walks, in our own C++ simulator, assumed 100x faster than real time on each of 4 cores: about 13 minutes |
| Train the small network by copying the controller | Minutes | Plain supervised learning on recorded states and muscle signals |

## 5. G1: characters that move by muscle

### 5.1 How muscles move (what the code must copy)

This is standard physiology, written from general knowledge. Check the constants against a textbook or the
papers before fixing them in code.

| Real thing | Plain meaning | In code |
|---|---|---|
| Muscles only pull | Each joint needs one muscle on each side | Muscles come in opposing pairs |
| Force depends on length | Strongest near its resting length | Force curve over length |
| Force depends on speed | Weaker while shortening fast, stronger while being stretched | Force curve over speed (Hill model) |
| Tendons stretch and spring back | Saves energy in running | A spring in series with the muscle |
| Muscles switch on and off with delay | About 10 ms on, about 40 ms off | A first-order filter on each muscle signal |
| Small fibres fire first | Gentle effort is smooth and cheap | Effort cost grows faster than effort |
| Reflexes | A stretched or loaded muscle gets a signal back from the spine, a few ms to tens of ms late | Delayed feedback rules: length, speed, force, foot contact |
| Spinal rhythm | The cord can keep a walking beat without the brain | A phase clock; for us it can lock to the music tempo |
| Muscles work in groups | A few patterns explain most movement | The small network outputs a few group signals plus corrections |

### 5.2 Choice of method

| Source | What it gives | Licence or code | Use |
|---|---|---|---|
| Song and Geyer 2015, J. Physiology 593 | Reflex-based walking; later summaries list running, slopes, stairs, turning. Owner's note: 3D model with 22 muscles and 82 numbers (not checked against the paper) | Paper. No licence found for the original Simulink code | **Main method.** Cheap, no data, runs on M2 |
| NeuMove `spinal-locomotion-control` | MATLAB comparison of reflex controllers | BSD 3-Clause (checked) | Reference and cross-check |
| Geijtenbeek 2013, ACM TOG | Muscle placement and control found by search, for many body shapes | Paper; no code found | Idea for creatures that are not human |
| Schumacher 2023, arXiv 2309.02976 | Walking with many muscles, no demonstrations | `deprl` package lists MIT on PyPI (check the repo) | Later, offline on a bigger machine only |
| Yu, Turk, Liu 2018, arXiv 1801.08093 | Symmetric low-energy gaits, joint motors and not muscles | Paper; no code found | Take the two reward ideas: mirror symmetry, low energy |
| FreeMusco, arXiv 2511.14205 | Motion-free muscle control with a learned model, 120 muscles | No code or licence found | Ideas only |
| Sprinter and "Bolt" simulator, arXiv 2609.11083 | Fast GPU muscle simulation, sprinting | Release promised, not found | Watch; not usable now |

Plan: write our own small rigid body and muscle simulator in C++, tune a reflex controller with CMA-ES (a
standard search method), then copy that controller into a micro network so one node can blend speed, slope,
body size and mood smoothly.

### 5.3 Body

| Part | Source | Licence | Notes |
|---|---|---|---|
| Body shape | Anny (naver/anny) with MakeHuman data | Code Apache 2.0, data CC0 (checked) | **Use.** Never use its `smplx` topology or download pack: non-commercial |
| Face controls | Anny face units pack | CC0 (checked) | Use |
| Alternative body | MHR (facebookresearch/MHR) | README says Apache 2.0; model files download separately | Read the licence inside the asset archive before use |
| Muscle layout | myo_sim legs and trunk as a reference | Repo says Apache 2.0 | **Do not use its arm or hand models in the product:** their READMEs say they come from the MoBL OpenSim model, whose published terms are non-commercial (from a mirror of the model, not the SimTK licence itself) |
| Motion data | AMASS and SMPL | Non-commercial | Never |

Skinning: start with what `src/core/Skinning.h` does (linear blend). Then add a smoothing corrective of the
"delta mush" kind for elbows and knees. **Patent status of delta mush and Direct Delta Mush was not confirmed**
(one search found no patent, which proves nothing). Before shipping it, search Google Patents for Mancewicz,
Le and Lewis, and the assignees Rhythm and Hues and Electronic Arts.

### 5.4 Turning, getting up, faces, hands

| Skill | Method | Honest note |
|---|---|---|
| Turning | Heading input to the reflex controller: hip rotation and foot placement gains | Reflex models report turning. Sharp turns on the spot may need their own tuned set |
| Running | Second tuned parameter set, blended by the network | The walk to run change is the risky part |
| Getting up | A separate controller in phases (roll, push up, kneel, stand), each phase found by search | **Hardest item.** No source here gives it cheaply. May end as a physics-checked pose sequence |
| Falling | The muscle simulation does it, with muscle tone turned down | Comes almost free |
| Hands | 3 or 4 shared finger patterns (open, grip, pinch, point) on joint springs, no muscles | Not dexterous. No object manipulation |
| Face | Face units driven by rules: blink rate, gaze targets, breathing, mouth from the audio level | No true speech lip sync |
| Skin and muscle bulge | Each muscle's activation swells a capsule that pushes nearby skin | A look, not tissue simulation |

### 5.5 Build order for G1

| Step | Build | Done when | Size |
|---|---|---|---|
| M1 | Ruler and simulator: rigid links, ground contact, Hill muscles, activation delay, fixed step; headless test | A standing leg model matches its own reference run bit for bit; speed printed (target 100x real time) | M |
| M2 | Flat 2D walker, reflex controller, CMA-ES tool in `tools/` | Walks 30 s; foot slide and joint ranges reported | M |
| M3 | Slope, stairs, push | The four G1 ground cases pass in 2D | M |
| M4 | 3D, turning, 22 muscles | The four cases pass in 3D; turns 90 degrees without falling | L |
| M5 | Micro network copied from tuned controllers; speed, slope, size, mood, tempo inputs | Same tests pass with the network; 1 ms per character | M |
| M6 | Body: Anny import, skin binding, corrective smooth, muscle bulge | Still picture at full knee bend without collapse | M |
| M7 | Running, hands, face | Visible test sheet for the owner | M |
| M8 | Getting up | Rises from back and from front in 8 of 10 seeds, or the owner accepts the pose version | L |

Stop rule: if M2 cannot reach a stable walk after three real attempts, switch to a torque-driven walker (Yu 2018
rewards) with muscles for looks only, and tell the owner.

## 6. G2: landscape and foliage

### 6.1 Terrain

| Piece | Method | Source and licence |
|---|---|---|
| Base shape | Layered noise with slopes computed exactly, with warping | Own code |
| Fast erosion look | A filter that adds gullies from the local slope, no simulation, tile friendly | Idea from Rune Skovbo Johansen's filter (blog, March 2026). Code is MPL 2.0: read, never copy; write ours from a description in our own words |
| True multi-scale erosion | Erode at coarse size, then refine at each finer level | Schott and others 2024, ACM TOG 43(4). Code at H-Schott/MultiScaleErosion is **MIT** (checked), so it may be ported with its notice |
| Masks for materials | Height, slope, flow amount, deposit amount as outputs | Own code; needs engine layers and masks (realtime-engine row 3.6) |
| Live detail | Chunks with coarser mesh far away | Own code |

Order: CPU first and correct, then Metal compute if the 2 s target is missed.

### 6.2 Plants

| Piece | Method | Source and licence |
|---|---|---|
| Branch shape | Grow toward free space and light; thickness follows the branches above | Runions 2007 space colonization; Palubicki 2009 self-organizing trees. Papers |
| Detail in bark and forks | Bundles of strands | Li and others 2025 (SIGGRAPH). Paper; code licence not checked. Later step, close-ups only |
| Forest layout | Plants compete for light and space; age and species vary; slope and water from the terrain decide who lives | Makowski and others 2019, Synthetic Silviculture (ACM TOG 38(4)). Paper; no code found |
| Leaves and grass | Cards with cut-outs and light passing through; grass as instanced blades | Engine already tests leaf holes inside one ray walk (`feature/engine-10x-main`) |
| Variety cheaply | 8 to 16 tree meshes per species, then instance with random turn, scale and colour | Instance on Points exists |

### 6.3 Big forests on the M2

Measured today (engine plan row 5.5): city 55 ms and 448 MB; forest of 1,601 trees and 21 million triangles
637 ms and 453 MB; mesh levels of detail gave only 6 % and were dropped. The cost is rays passing through many
overlapping tree boxes, so it grows with pixel count. Memory is not the problem.

| Try, in order | Idea | Keep only if |
|---|---|---|
| 1 | Profile rays per pixel and boxes hit | Always (ruler) |
| 2 | Far trees become a simple stand-in **for rays only** (voxel or a few cards), full mesh on screen | 2x faster, FLIP change 0.01 or less |
| 3 | No shadow and bounce rays into single leaves past a distance; use a canopy density instead | 2x faster, same limit |
| 4 | Far trees become pictures (impostors) in raster | 2x faster, no popping in an orbit |
| 5 | Lower the traced resolution for foliage and upscale with MetalFX temporal | 30 fps reached |

Nanite Foliage (Unreal) uses voxels far away. AMD's tetrahedral cages animate huge foliage, tested on a much
larger GPU. Both are ideas for later; neither is a drop-in for M2.

### 6.4 Test for G2

| Check | How |
|---|---|
| Erosion reads as real | Flow map shows branching rivers; dead pits under 0.1 %; owner picks the better of two renders, ours and Blender's noise terrain |
| Picture matches Cycles | Export the same scene, `tools/blender-ab`: live 0.15, settle 0.05 (FLIP) |
| Speed | 1024 x 1024 terrain time; forest frame time and GPU memory with `tools/scale-budget` |
| No repeats | No two neighbouring trees look the same in a still |

Fairness note: Blender has strong add-ons for terrain and trees. The test uses what ships or installs free, and
says which version was used.

### 6.5 Build order for G2

| Step | Build | Done when | Size |
|---|---|---|---|
| L1 | Terrain node: noise plus erosion filter, masks as outputs | Time and pit tests pass | M |
| L2 | Multi-scale erosion | Rivers branch at two or more sizes | M |
| L3 | Tree grower (space colonization), bark, leaf cards | 3 species, each from text or a few knobs | M |
| L4 | Forest layout from terrain masks | 1,600 trees placed in 1 s or less | S |
| L5 | Ray cost work (table 6.3) | 33 ms live, or a written number for how far it got | L |
| L6 | Strand detail for close-ups | Owner asks for it | M |

## 7. G3: bounce light that follows the scene

### 7.1 What exists now (read from the code on `feature/engine-10x-main`)

| Path | Bounce light | When the scene changes | Where |
|---|---|---|---|
| GL Raster | Grid of up to 4,096 probes, traced by the GL path tracer | Keeps old probes while things move, rebuilds all of them once the scene holds still | `Render3DPathTraceCook.cpp`, `UpdateProbes` |
| Live (Metal) | One cosine ray from one pixel in each 2 x 2 block per frame; a second bounce every other 4-frame cycle; a rough tail for later bounces; reuses last frame's light for hits seen on screen; 4 cleaning passes | Blends 15 % new per frame (60 % when the camera moves). History is read at the **same pixel**: not moved with the picture. Object and lamp changes are not detected | `MetalDevice.mm`: `tr_fs`, `res_fs`, `histAt` |
| Settle and path trace | Full | Restarts | the reference |

From the 15 % blend alone, a switched-off lamp takes about 19 frames to fade to 5 % (about 0.6 s at 30 fps), and
screen reuse adds to that. Off-screen hits have only the rough tail. The engine's own review also lists blotchy
bounce light on interior walls.

### 7.2 What to add

| Step | What | Why | Sources and licence |
|---|---|---|---|
| B0 | Ruler: scripted lamp off, door open, wall moved. Report frames to 95 %, FLIP during the move and after 1 s. Same scene in EEVEE and Cycles | No tuning without it | `tools/blender-ab` |
| B1 | Move history with the picture (motion per pixel), reject it where depth or normal disagree | Stops ghosts and smearing when the camera or objects move | Standard SVGF practice (Schied 2017). Papers |
| B2 | Notice changed light: re-trace a few old samples and, where they differ, trust the new frame more | Lamp changes react in a few frames | A-SVGF (Schied 2018). NVIDIA has a related patent on temporal gradients (US 12,437,371, seen listed, not read): check before building |
| B3 | A small light memory in world space (hash grid of cells), refreshed with a fixed ray budget, aging out old cells | True many-bounce light, also off screen; replaces the rough tail | Idea from AMD GI-1.0 (2022 technical report). Write our own from the report; the Capsaicin code licence was not confirmed |
| B4 | Use that memory for reflections, fog and the raster path | One source of bounce light for all | Own code |
| B5 | Better cleaning with the existing guides; variance-guided filter sizes | We cannot use MetalFX denoising on M2 | Own code |

**Do not build screen or world "reservoir reuse" (ReSTIR) without a legal check.** NVIDIA holds US 11,315,310
on reservoir-based spatiotemporal resampling for global illumination (granted 2022). The engine plan names
ReSTIR GI as a goal; the code today only picks lights with a single-slot weighted draw and does not reuse across
pixels or frames. The NVIDIA probe (DDGI) application US 2021/0012562 showed as abandoned on Google Patents in
a search; related filings were not checked.

### 7.3 Test for G3

| Check | Pass |
|---|---|
| Lamp off, door opened, wall moved | 95 % of settled value within 0.5 s |
| 1 s after the change | FLIP 0.15 or less against Cycles |
| During the change | No trail or ghost visible in a frame strip |
| Still scene | No more flicker than today, and no worse on any existing live case |
| Speed and memory | 30 fps at 1080p on the three speed scenes; the light memory 64 MB or less |
| Against EEVEE | Same change, side by side: EEVEE probe volumes show old light until baked again (Blender manual) |

Blender's Cycles also follows every change, but by starting over and waiting for samples. That is the honest
comparison: we aim to respond almost at once, not to beat Cycles on final quality.

## 8. Where Blender stands

| Area | Blender | Our opening | Checked? |
|---|---|---|---|
| Rigging and animation | Very strong manual tools (Rigify, IK, constraints, NLA). Motion is keyed, captured or bought | Motion that reacts to ground and music with no keys | From general knowledge |
| Skin correction | Has a Corrective Smooth modifier (delta mush kind) | Parity only | From general knowledge |
| Hair and cloth | New node-based hair dynamics arrived in 5.2, marked experimental | Not in this plan | Search summary |
| Terrain and trees | Add-ons (for example A.N.T. Landscape, Sapling) and Geometry Nodes | Erosion and ecosystem built in, live | From general knowledge |
| Final render | Cycles is excellent; use it as the judge | None. Aim to match | Engine plan measurements |
| Real-time light | EEVEE: screen-space tracing plus probe volumes that need a manual bake | Unbaked light that follows changes | Manual (probe bake) by search |

## 9. Order of all the work, and decisions taken

| Order | Block | Why here |
|---|---|---|
| 1 | A0, A1, A3, A4 (ruler, registry, discovery, warm session) | Everything after it is built once and is reachable by agents at once |
| 2 | B0, B1, B2 (light responds) | Smallest visible win; the base exists |
| 3 | A2, A5 (object tree, one MCP) | Agents can then build and check the later work |
| 4 | A6, A7 (behaviour out of panels, script host), starting with 3D scene and edit mode | Deep reach, department by department |
| 5 | L1, L2 (terrain) | Self-contained; also gives G1 real ground |
| 6 | M1 to M3 (2D walker) | CPU work, proves the hardest idea early |
| 7 | A8 (why, measure, verify, variants) | The part no other tool does well |
| 8 | B3 to B5, L3, L4, L5 (light memory, trees, forests) | Needs terrain and lighting |
| 9 | M4 to M6 (3D body), A9 (engine apart from window) | Needs the walker and a settled command layer |
| 10 | M7, M8, L6, A10 | Polish, the hardest item, the stable contract |

This is a long programme, not one session. Finish a step, meet its "done when", commit, take the next. G0 and
the 3D blocks can interleave, but one build at a time.

**Decisions** (owner delegated them on 2026-12-22: "take your decisions". Record them in
`docs/project/DECISIONS.md` when building starts):

| # | Decision |
|---|---|
| 1 | Add three nodes: Terrain, Tree (separate from L-System) and Walker |
| 2 | The human body is a mode of Model 3D, not a new node |
| 3 | Body and face data ship as a downloadable extension, not in the installer |
| 4 | Add `infinite api`, `infinite capabilities`, `infinite serve`, one MCP server and glTF export |
| 5 | Split the engine core from the window, one department at a time, after the command layer works |
| 6 | Scripts run in the built-in QuickJS; Python is a client outside, not an embedded runtime |
| 7 | Start from `main` once the engine branch is in it. Until then, do the G0 steps, which can start from `main`, and do engine light work on the engine branch |

**Not decided by this plan:** merging to `main`, releasing, spending, and any legal question (patents, unclear
licences). Those stay with the owner.

## 10. Licences in one table

| Item | Licence | Can we ship it? |
|---|---|---|
| Anny code and MakeHuman data, face units | Apache 2.0, CC0 | Yes, keep notices |
| Anny `smplx` part | Non-commercial | No |
| MHR | Apache 2.0 in README | After reading the asset archive licence |
| myo_sim | Apache 2.0 in repo | Legs and trunk as reference; not arms or hands (MoBL origin) |
| AMASS, SMPL | Non-commercial | No |
| NeuMove spinal controllers | BSD 3-Clause | Yes, keep notice |
| `deprl` | MIT on PyPI | Offline tool only; check the repo |
| Schott multi-scale erosion code | MIT | Yes, keep notice |
| Johansen erosion filter | MPL 2.0 | No copying. Own code from the idea |
| FreeMusco, Bolt | None found | Ideas only |
| Papers | Not a code licence | Implement from the paper; patents are a separate check |

## 11. What was not checked

| Item | State |
|---|---|
| Song and Geyer numbers (22 muscles, 82 parameters) and behaviour list | Paper not opened; the hosts for arXiv and PubMed Central were blocked |
| FreeMusco and sprinter papers | Read only through search summaries |
| Delta mush patents | No answer either way |
| ReSTIR, DDGI, temporal gradient patents | Seen in search results, claims not read. This plan is not legal advice |
| Capsaicin licence, Li 2025 code licence | Not confirmed |
| All M2 speed estimates in section 4 | Not measured |
| The command surface in section 3.2 | Read from code and docs, not run. "No 3D model export" and "no command list" come from searches, so check again in step A0. The "Today" column in section 3.5 is a first reading, not a measurement |
| Engine numbers quoted here | From the engine plan files; not re-run |
