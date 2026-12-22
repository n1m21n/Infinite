# PLAN 3D GOALS: moving characters, living landscapes, light that follows

Written 2026-12-22. Plan only: no engine code was changed. It is meant to be read on its own by the session
that builds it.

Aim: Infinite's 3D as good as Blender where Blender is strong, and clearly ahead where Blender is slow, baked or
manual. "Generations ahead" cannot be measured, so each goal below has a number or a visible test instead.

**The point of the whole plan:** Infinite is the owner's own engine with all the parts of 3D. The node canvas is
the friendly front door for people learning the basics. The same engine must be fully driveable by agents with
commands, with no window. G0 is therefore the base goal, and G1 to G3 are built on it.

## 1. Goals

| # | Goal | The test against Blender | Numbers to pass (on the M2, 8 GB) | Where Infinite is today |
|---|---|---|---|---|
| G0 | An engine that agents can drive completely: every part of 3D reachable by command, with no window, and easy to discover | The same fixed set of 3D jobs given to one agent twice: with Blender headless and its Python API, and with Infinite | 100 % of commands described in one registry and tested. Agent passes 90 % of the jobs, with fewer calls and less time than with Blender. A warm edit and re-look in 1 s or less | Headless render, an `infinite` command, live RPC and two MCP servers exist. Not one complete surface |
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
| Repo rules | `AGENTS.md`, `docs/project/DECISIONS.md`, the skill for each area. New nodes, panels and modes need the owner's yes (section 9) |
| Licences | Infinite is MIT. Any open code may be read; copyleft code is never copied or translated. MIT, BSD, Apache 2.0 and zlib code may be ported with its notice |
| Three platforms | Metal work needs a fallback or a clear "not on this platform" for Windows and Linux |
| Determinism | The same patch gives the same frames. Sims use a fixed time step and a state cache (`src/nodes/SimCache.h`) |
| Machine | M2, 8 GB shared memory. One build or one heavy job at a time |

## 3. G0: one engine, two front doors

```
   PEOPLE                                   AGENTS AND SCRIPTS
   node canvas, panels, 3D View             `infinite` command, MCP, script library
            \                                      /
             \                                    /
              ONE COMMAND REGISTRY  (name, arguments, result, errors)
                                |
              ONE ENGINE (scene, geometry, materials, light, animation,
                          sims, terrain, plants, characters, render)
                                |
                    live app   or   a warm headless session
```

The rule: **nothing may exist only in the window.** A feature is not finished until it has its commands.

### 3.1 What exists today (read from the repo, not run)

| Piece | State |
|---|---|
| One door for agent calls | `HandleRpcCommand` in `src/app/graph/Rpc.cpp`: window RPC, headless `--edit`, batches and the Terminal all go through it. Keep it |
| Command dispatch | Long if/else chains over `Rpc.cpp`, `RpcApp.cpp`, `RpcTerminal.cpp`, `RpcTimeline.cpp` (about 4,300 lines). No single machine-readable list of commands with argument types was found |
| Node knowledge | `--describe` lists node types, controls, inputs and outputs. Node controls are already declared as table rows (`params::Row`). This is the pattern to copy for commands |
| `infinite` command | Many verbs: look, edit, patch, timeline, code, see and hear. Batch is one undo step. Errors carry a code, a hint and fixed exit codes |
| Headless | `--validate`, `--explain`, `--frame`, `--render`, `--edit`, `--audio-summary`. Needs a graphics driver and a hidden window; Linux needs a virtual display |
| Warm session | `--frame --batch --serve` only, for still frames. `--edit` reads and writes a file each time |
| MCP | Two servers with different tools: the npm one (12, mostly render and check) and the Python one (14). Neither is the full command set |
| Not reachable without the window | Selecting mesh elements by mouse, sculpt strokes, 3D View scene items, gizmos and overlays (`docs/headless/GUIDE.md`) |
| Addressing | A node is an index, `selected`, or a title or type that only one node has |
| Tests | `tools/ai-engine/task_bench.py`, `edit_fuzz.py`, the Agent bench workflow, `tools/agent-surface/check_surface.py` |

### 3.2 What to build

| Step | What | Done when | Size |
|---|---|---|---|
| A0 | Ruler: list every user action (menus, panels, 3D View, mouse tools) and mark which has a command. Write 20 3D agent jobs (build a scene, light it, rig and pose, scatter a forest, animate, render, fix a broken patch) and run them on Infinite and on Blender headless | A coverage number and a baseline score | S |
| A1 | **Command registry.** Each command declared once: name, arguments with types and ranges, result shape, error codes, changes the patch or not, needs a window or not. Move the if/else commands into it a group at a time | RPC, `--edit`, CLI verbs, help and docs are all generated from it; old names still work | L |
| A2 | **Generated front ends.** One MCP server with every command, plus a small script library. Retire the hand-written duplicate tool lists after the new one passes their tests | A new command appears everywhere with no extra code | M |
| A3 | **One call to learn everything.** `infinite capabilities --json`: commands, nodes, controls, recipes, file formats, limits, and what this machine cannot do (for example no MetalFX denoise) | An agent with only this output passes the jobs, without searching the source | S |
| A4 | **Warm engine session.** `infinite serve`: a long-running headless process that holds a patch and speaks the same protocol as the live app: edit, look, render, undo. Long jobs return a job id with progress and cancel | Same commands work on the live app and on the server; warm edit and re-look in 1 s or less | M |
| A5 | **Eyes and measurements.** Picture, render passes, object id and pick by name, world boxes, overlap and floating-object checks, frame statistics, audio summary, difference of two states | An agent can find a wrong object position without a person | M |
| A6 | **Stable names.** Every node and scene object has a lasting name that survives save, load and delete | A script written yesterday still targets the right thing | M |
| A7 | **Close the window-only gaps.** 3D View scene items, element selection by rule, sculpt strokes as data | Coverage list from A0 reads 100 %, or each exception is agreed by the owner | M |
| A8 | **Engine core apart from the window.** A library with no UI code, and offscreen graphics (no hidden window, no virtual display) | The server runs on a machine with no screen session; the app links the same library | L |

Order: A0, A1, A3 and A4 first. A8 is the largest change and can follow, moving one department at a time.

### 3.3 Every part of 3D gets the same treatment

For each row: create, change, read back, measure and render, all by command.

| Department | Comes from |
|---|---|
| Scene, objects, transforms, cameras, lights | Exists as nodes; close the 3D View gap (A7) |
| Geometry, mesh edit, sculpt, scatter, instances | Exists; selection and strokes (A7) |
| Materials and textures | Exists; layers and masks are engine plan row 3.6 |
| Rig, pose, IK, animation, timeline | Exists in part; muscle characters are G1 |
| Simulation | `docs/plans/sim-10x/` |
| Terrain and plants | G2 |
| Light and render | Engine plan and G3 |
| Import and export | glTF import exists. No 3D model export was found by a code search; add glTF export |

### 3.4 Rules for every new feature (G1 to G3 included)

| Rule | Example |
|---|---|
| It ships with its commands, schema and one test | The Terrain node is not done until an agent can make, change, measure and render terrain |
| Every answer says what changed | An edit returns the changed values and any new warnings |
| Every error says how to fix it | Code, message, hint, nearest valid value |
| One batch is one undo step, and a failed batch changes nothing | Keep the current behaviour |
| Same input, same output | Needed for agents to check their own work |

### 3.5 The honest comparison with Blender

Blender already runs headless and has a very deep Python API. That is a strong position, not a weak one. Where
Infinite can be ahead: one typed list an agent can read in one call, checks before running, errors that teach,
deterministic renders, a warm session, and built-in ways to judge the result. The A0 jobs decide whether that is
true.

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

## 9. Order of all the work, and owner decisions

| Order | Block | Why here |
|---|---|---|
| 1 | A0, A1, A3, A4 (registry, discovery, warm session) | Everything after it is built once and reachable by agents at once |
| 2 | B0, B1, B2 (light responds) | Smallest visible win; the base exists |
| 3 | A2, A5, A6 (one MCP, eyes, stable names) | Agents can then build and check the later work |
| 4 | L1, L2 (terrain) | Self-contained; also gives G1 real ground |
| 5 | M1 to M3 (2D walker) | CPU work, proves the hardest idea early |
| 6 | B3 to B5 (light memory) | Also helps forests |
| 7 | L3, L4, L5 (trees and forests) | Needs terrain and lighting |
| 8 | A7, M4 to M6 (window gaps, 3D body) | Needs the walker |
| 9 | A8, M7, M8, L6 | Engine split, polish and the hardest item |

**Ask the owner before building (yes or no each):**

| # | Question | Suggested answer |
|---|---|---|
| 1 | New node: Terrain | Yes |
| 2 | New node: Tree (or a new mode of L-System) | New node |
| 3 | New node: Walker (muscle character) | Yes |
| 4 | New node or Model 3D mode: Body (Anny) | Mode of Model 3D |
| 5 | Body and face data as a downloadable extension, not inside the installer | Yes (same rule as other models) |
| 6 | Start from `main` after the engine branch merges | Yes |
| 7 | Split the engine core from the window (A8), department by department | Yes, after A1 to A4 work |
| 8 | New verbs `serve` and `capabilities`, one merged MCP server, glTF export | Yes |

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
| The command surface in section 3.1 | Read from code and docs, not run. "No 3D model export" and "no command list" come from searches, so check again in step A0 |
| Engine numbers quoted here | From the engine plan files; not re-run |
