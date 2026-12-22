# PLAN_SIM_10X: Infinite's physics and simulation, about 10x faster at the same quality

Written 2026-12-22 from a read of n1m21n/infinite at commit 9d2fd86 (main). Plan only: no engine code was changed.
Modeled on the path tracer's PLAN_10X: one table per department, then the order of work.

Target machine: Naman's M2 Mac, 8 GB shared memory, no ray tracing hardware. GPU work goes through Metal compute
(the engine's RHI already has a Metal device with compute kernels); the GL 4.1 app has no compute shaders, which is
why the particle system today runs as fragment-shader ping-pong.

Every speed number in this plan is an estimate until the ruler in Block S0 measures it. Nothing here has been timed.

---

## 1. The rules every change follows

| Rule | Why |
|---|---|
| One before-and-after check per area, against a full-quality reference. Not lots of runs. | Naman's words: "without like hampering the quality" |
| The reference is the existing Blender A/B (`tools/blender-ab/physics.py`, baselines in `baseline_physics.json`, pass if within 10 % of baseline) plus, for every rewrite, the old Infinite solver run at high settings on the same scene | Blender says what is right; the old solver says what saved patches look like today |
| A saved patch must play back the same as before unless Naman opts in | A rewrite that changes how `iterations` or `stiffness` feel would quietly change every old patch. New solvers ship as a mode; old patches keep the classic one |
| Deterministic: the same patch plays the same way every run, every frame rate | Already a promise in Rigid Bodies and the sim header (transport time, fixed 1/120 s step). `tools/determinism-check.py` exists. GPU kernels must not sum with float atomics in an order that changes run to run |
| Each idea is marked SAME (result matches within test noise) or LOOK (can change the look, needs Naman's eye on one still) | So he knows which changes are free and which need his yes |
| One heavy job at a time on the 8 GB Mac; renders through `ire` | His standing rules |

---

## 2. What exists today

| Area | Node | Method | CPU or GPU | Data and memory | Time stepping | Iterations | Cache |
|---|---|---|---|---|---|---|---|
| Cloth and soft body | Cloth (`src/nodes/SimulationNodes.*`, `ClothNode`) | Position based dynamics, Verlet, Gauss-Seidel distance constraints (stretch on edges, bend across shared edges), shape retention pull for soft solids, one optional mesh collider, ground plane | CPU, one thread | Positions as flat float arrays on welded points (good); collider triangles in an `unordered_map` grid of triangle lists | Fixed 1/120 s with an accumulator, transport clock, drops time past 0.25 s | `iterations` 6 (up to 40); stiffness depends on iterations and step size (plain PBD, not XPBD) | None. Scrubbing back resets and re-simulates from the start |
| Rigid bodies | Rigid Bodies (`RigidBodyNode.*`) | Sequential impulses with warm starting; box, sphere or convex hull; contacts are body sample points tested inside the other body's planes | CPU, one thread | Up to 256 bodies (`kMaxBodies`) | Fixed 1/120 s | `iterations` 12 | Yes: a snapshot every 0.25 s (up to 20 minutes) so scrubbing resumes from the nearest one |
| Particles | Particle System (`ParticleSystemNode`) | Emit, gravity, drag, value-noise turbulence. No collisions, no forces between particles, no force fields | GPU (GL fragment ping-pong) up to 1,048,576; CPU fallback up to 200k on up to 8 threads | 3 state textures per buffer: 2 x RGBA32F (position+age, velocity+life) and 1 x RGBA16F (colour), two buffers; about 80 MB at 1M | Fixed 1/120 s | n/a | None |
| 2D fluid (picture) | Fluid (`FluidNode.*`) | Stable fluids on a staggered (MAC) grid, vorticity confinement, multigrid V-cycle pressure solve warm-started from last frame. Already a modern design | GPU (GL fragment passes) | Velocity, pressure, divergence, residual all RGBA32F (only 1 or 2 channels used); obstacles RGBA16F | One step per cook, assumed 60 fps (so speed of flow depends on frame rate, unlike the 3D sims) | `pressureIterations` 20 (fine-grid smoothing) + 6 per coarse level + 30 at the coarsest | None |
| Water surface | Ocean (`OceanNode.*`) | Summed Gerstner waves, closed form, no state | CPU per vertex | `resolution` 96 grid | Pure function of transport time | n/a | Not needed |
| Smoke, fog, cloud (look) | Volume (`VolumeNode.*`) | Ray-marched noise density shaped as fog, plume or cloud, drifting with a wind direction. A look, not a simulation | GPU fragment | n/a | n/a | `steps` (march quality) | n/a |
| Hair and fur | Fur (`src/core/MeshFur.cpp`) | Strands grown and drooped by a gravity formula, no dynamics | CPU | n/a | n/a | n/a | n/a |
| Custom sims | Feedback 3D (`GeometryFeedbackNode`) | One-frame delay so a point chain can loop into itself (flocking, growth) | GPU points stay on GPU | ping-pong targets | per cook | n/a | n/a |

Note: the node called Wind (`WindNode.*`) is a wind instrument synth (clarinet, sax, flute, brass), not air. Air
movement exists only as fixed wind and turbulence knobs inside Cloth and Particle System.

### Missing entirely

| Missing | What people would expect | Where it would come from in this plan |
|---|---|---|
| 3D smoke and fire simulation | Blender Mantaflow smoke and fire | Block D6 |
| 3D liquid simulation (pouring, splashing water) | Blender Mantaflow liquid, FLIP | Block D7 |
| Sand, snow, mud, jelly | Houdini MPM, Blender has none built in | Block D8 |
| A wind or force field node that every sim reads | Blender force fields (wind, turbulence, vortex) | Block D5 |
| Cloth self-collision | Blender cloth self-collision | Block D1 |
| Hair dynamics (strands that swing) | Blender hair dynamics | Block D9 |
| Particles that hit things (ground, meshes) | Blender particle collision | Block D3 |
| Breaking objects (fracture) | Blender Cell Fracture plus rigid bodies | Block D9 |
| A sim cache for every sim | Blender's bake to disk | Block D0 |

---

## 3. Why sims "blow up the PC" in Blender, and what that means for Infinite

| Blender cost | Infinite today | What we do differently |
|---|---|---|
| Mantaflow smoke and liquid run on the CPU on full dense grids | No 3D grid sims yet | Build them GPU-first, on grids that store only active cells |
| Bakes write huge per-frame cache files | No cache at all (except rigid snapshots), so every rewind or render chunk re-simulates | A RAM-first state cache with small key states, disk only when asked |
| Cloth collision against dense hero meshes | One collider, nearest-triangle search in a hash map | A signed distance field of the collider, built once, one lookup per point |
| Big sims do not fit in 8 GB | Particles already GPU; grids would be the risk | Half-precision storage for fields that can take it, active-cell storage, one sim domain budget |

---

## 4. Block S0: the ruler (first, small)

Same idea as SPEED_PLAN's S0: measure before changing anything.

| Step | What | Done when |
|---|---|---|
| S0.1 | Warm timing for sims in `tools/blender-ab/physics.py` (or a sibling `sim_speed.py`): one launch, then ms per simulated second for each case, the build time apart | one number per case, repeatable within 5 % |
| S0.2 | Add big cases next to the small A/B ones, because today's cases (a 21 x 21 cloth, 4 cubes) are too small to show speed: cloth 100 x 100 and 300 x 300 over the deer collider; 250 rigid cubes into a box; 1M particles; Fluid at 1920 x 1080 half res | each runs headless with `--frame` |
| S0.3 | Blender times for the same big cases (Blender's own bake time, one bake at a time) | a "Blender" column, so "10x vs Blender" is a real number |
| S0.4 | Memory column: peak GPU bytes (`Bench::GpuMem` already counts textures and readbacks) and peak RAM | fits-in-8-GB is a checked number |

The one quality check per area is defined in each department below, using these cases.

---

## 5. Departments

### D0. Shared ground for every sim (do first; everything else stands on it)

| Item | What is there now | What slows it | The fix | Expected gain | Quality | The one check |
|---|---|---|---|---|---|---|
| D0.1 Sim cache | Cloth and particles re-simulate from the start on every rewind and every render chunk; rigid has 0.25 s snapshots | A 20 s shot scrubbed 10 times simulates 200 s. Each render chunk re-simulates the whole lead-in | One shared cache: a key state every 0.25 s in RAM (positions and velocities, half precision for velocities and colour), frames between replayed; optional disk save beside the patch for renders. Reuse Rigid's snapshot code as the model | Scrubbing and re-rendering: 10x to 100x (estimate), because the sim runs once | SAME, if key states keep full precision positions. Exactly reproduces the run | Render frames 0..90 straight, then scrub to 45 and render 45..90 from cache: vertex positions match bit for bit |
| D0.2 Metal compute sim core | GL fragment ping-pong for particles and 2D fluid; CPU for cloth and rigid | Fragment passes cannot scatter, cannot use atomics, need full-screen draws per pass; CPU sims are single threaded | A small library of Metal compute kernels in `src/engine/rhi/` that all sims share: spatial hash build (counting sort, no float atomics), prefix sum, gather, SDF sample, field sample. GL path stays as fallback, CPU as last fallback (same three tiers particles use now) | Enabler; gains are counted in each department | SAME (it is plumbing) | Each kernel has a CPU twin; the self test compares them on random input |
| D0.3 Keep sim data on the GPU | Cloth writes a CPU `Mesh`, then `RecalculateNormals` copies the whole mesh every frame, then the engine uploads it and refits the BVH | A full copy plus upload per frame; for 100k verts that is several MB per frame each way | GPU sims write the vertex buffer the Metal renderer reads, normals computed in a kernel, BVH refit (already supported: `UpdateMesh` refits in place). CPU copy only when a CPU node downstream asks, the same lazy readback particles use | 2x to 5x on big cloth frames (estimate) | SAME | Same frame rendered both ways: picture FLIP below 0.001 |
| D0.4 Collider as a distance field | Cloth: nearest triangle within one hash cell (`std::unordered_map`), so a point near a cell border can miss the closer triangle | Hash map lookups and triangle tests per point per step | Bake each static collider once into a narrow-band signed distance field (a 3D texture, about 128^3 at fp16 = 4 MB); one trilinear lookup gives distance and normal. Moving colliders: rebake only when the mesh changes, or keep the triangle path | 5x to 20x on collision cost (estimate); also lets GPU cloth, particles, liquid and smoke all use the same collider | LOOK, small: edges get rounded by the field's cell size. Fixes the border miss | `cloth_box` and `cloth_deer` stay within 10 % of baseline; check the box edge fold in one still |
| D0.5 One field input for wind and forces | Wind is a few numbers inside Cloth and Particles | Each sim has its own copy; nothing else can be pushed by wind | A field cable (see D5) that any sim samples at its points | Enabler | SAME for the default (constant wind) | Cloth with constant wind via knobs vs via the field node: identical vertices |

### D1. Cloth and soft bodies

| Item | What is there now | What slows it | The fix | Expected gain | Quality | The one check |
|---|---|---|---|---|---|---|
| D1.1 Threads and SIMD on the CPU (cheap first win) | Gauss-Seidel over all constraints in one thread | One core of 8; a serial loop | Colour the constraints once at build (a grid has about 4 to 8 colours), solve each colour in parallel on the P cores with NEON, fixed partition so it stays deterministic | 3x to 5x on cloths above about 5k points (estimate); none on tiny ones | LOOK, tiny: coloured order is a different Gauss-Seidel order. Converges to the same drape | All `cloth_*` cases within 10 % of baseline; vertex error vs old solver below 1 mm on `cloth_drape` |
| D1.2 XPBD with small steps (Macklin 2019) | 4 steps of 1/120 s per 30 fps frame, 6 iterations each = 24 sweeps a frame; stiffness changes with iterations and step | Many iterations per step converge slowly; the knob mixes "how stiff" with "how much work" | XPBD (compliance, so stiffness no longer depends on the iteration count) with substeps: for example 8 to 10 substeps of 1 iteration instead of 4 x 6. Map today's `stiffness` and `bending` to compliance so new patches feel the same, and keep the classic solver for saved patches | 2x to 3x fewer sweeps for equal or better stiffness (estimate, from the paper's results) | LOOK: stiffer and less stretchy at the same cost. Calibrated against Blender, so it should move closer to Blender, not away | All `cloth_*` A/B cases; refit `BEND_SCALE`; one side-by-side still of `cloth_drape` for Naman |
| D1.3 GPU cloth on Metal | CPU | Cloth over 20k points runs below real time on the CPU (estimate) | Same coloured XPBD as compute kernels, one kernel per colour per substep, collisions by SDF (D0.4), normals on GPU (D0.3) | 10x to 30x at 100k points vs today (estimate); for small cloths the CPU path stays, because dispatch overhead wins | SAME as D1.2 (same math) | GPU vs CPU XPBD on `cloth_deer`: vertex error below 0.1 mm |
| D1.4 Self-collision (missing) | None: cloth can pass through itself | n/a | Spatial hash of points on GPU (D0.2), point-point repulsion at a thickness, every 2nd substep | Costs speed (maybe 30 %) but is a quality feature | LOOK (better folds) | New A/B case: a sheet dropped onto the ground folding on itself, vs Blender with self-collision on |
| D1.5 Long-range attachments | Pinned cloth stretches under heavy load unless iterations go up | Iterations spent fighting stretch | Tether constraints from each point to its nearest pin (Kim 2012), one extra cheap constraint per point | Lets iterations drop by about half on pinned cloth (estimate) | LOOK, small: less sag stretch, closer to real fabric | `cloth_hammock` and `cloth_swing` within 10 % of baseline |

Kept from the coordinator's list: XPBD on GPU. Improved: start with threads on the CPU (no new GPU code, wins today), make the XPBD step a mode so old patches do not change.

### D2. Rigid bodies

| Item | What is there now | What slows it | The fix | Expected gain | Quality | The one check |
|---|---|---|---|---|---|---|
| D2.1 Broad phase | Every pair tested (n squared), cut by bounding spheres; cap 256 bodies | At 256 bodies, 32k pair tests a step; at 5,000 it would be 12 million | Sort-and-sweep on one axis, or a uniform grid; then raise the cap to a few thousand | 10x and more past 500 bodies (estimate); little at 4 bodies | SAME | Contact list identical (same pairs found) on `rb_stack`, `rb_topple` and a new 250-cube case |
| D2.2 Sleeping and islands | Every body solved every step, even resting ones | A settled pile costs as much as a falling one | Bodies under a speed threshold for 0.5 s sleep until touched; independent piles solved as separate islands, in parallel, fixed order | 2x to 10x once things settle (estimate) | LOOK, tiny: a sleeping body freezes exactly instead of creeping. Thresholds kept tight | `rb_stack` and `rb_topple` final poses within 10 % of baseline |
| D2.3 Real contact manifolds | Each body's sample points tested inside the other's planes; edge against edge is missed; up to many contacts per pair | Many contacts per pair to solve; corner-only contact makes tilted landings wrong (`rb_tilted` 0.15 and `rb_tilted_hull` 0.21 are the worst baselines) | SAT for boxes with face clipping (4 contacts), GJK and EPA for hulls, persistent manifolds keyed per feature (warm start already exists) | 1.5x to 3x fewer contacts to solve (estimate) | LOOK: closer to Blender. Should lower the `rb_tilted*` errors | All `rb_*` cases; `rb_tilted` and `rb_tilted_hull` must improve, the rest stay within 10 % |
| D2.4 Substeps instead of iterations (TGS) | 12 iterations a step | Iterations converge slowly on stacks | Fewer iterations with more substeps, the same idea as D1.2 | 1.5x to 2x (estimate) | LOOK, small: stacks steadier | `rb_stack` stays standing; all `rb_*` within 10 % |
| D2.5 GPU rigid bodies | n/a | Only worth it past a few thousand bodies | Later, only if Naman wants thousands of objects (debris, confetti). Until then, debris can be particles with instanced shapes | Skip for now | n/a | n/a |

### D3. Particles

| Item | What is there now | What slows it | The fix | Expected gain | Quality | The one check |
|---|---|---|---|---|---|---|
| D3.1 Metal compute step | GL fragment ping-pong over the whole active ring, alive count from an occlusion query a cook late | Dead slots still cost a pass; full-screen raster for a 1D job | Compute kernel over a compacted alive list, alive count by a prefix sum (exact, same frame) | 1.5x to 3x when many particles are dead (estimate) | SAME | `pt_stream` within 10 % of baseline; alive count matches the CPU path exactly |
| D3.2 Lighter state | Position+age and velocity+life in RGBA32F (32 bytes) plus colour RGBA16F | Bandwidth: about 80 MB moved each step at 1M | Position stays fp32; velocity, age and life to fp16 (velocity does not need fp32 here, unlike cloth where it is a position difference) | about 1.4x at 1M (estimate) | SAME within noise: check it | Mean height curve on `pt_stream` matches fp32 within 1 % |
| D3.3 Curl noise turbulence | Value noise per axis (not divergence free) | Not a speed issue | Curl of a noise field, so particles swirl without bunching | 0 (quality) | LOOK: swirlier, more like smoke | One still for Naman, old vs new |
| D3.4 Collisions (missing) | Particles fly through ground and meshes | n/a | Ground plane and SDF colliders (D0.4) with bounce and friction | Small cost | LOOK (new feature, off by default) | New A/B case: a stream onto the ground vs Blender particle collision |
| D3.5 Never read back by accident | `GetPointCloud()` reads every particle back to the CPU when any CPU node asks | A 1M-particle readback is about 40 MB per frame | Audit which downstream nodes force the readback; give them GPU paths, warn in the node when a readback happens | Up to 5x on patches that hit it (estimate) | SAME | `Bench::GpuMem::NoteReadback` stays at 0 bytes on the big particle case |

### D4. 2D Fluid (the picture fluid)

Already well built (MAC grid, multigrid, warm start). The gains are in memory traffic, not in the method.

| Item | What is there now | What slows it | The fix | Expected gain | Quality | The one check |
|---|---|---|---|---|---|---|
| D4.1 Right-sized textures | Velocity, pressure, divergence, residual, every multigrid level: RGBA32F (16 bytes a cell) though they use 1 or 2 channels | Bandwidth: the pressure solve reads and writes 4x the bytes it needs | Velocity RG32F, pressure, divergence and residual R32F, obstacles R8 | 2x to 3x on the pressure solve (estimate) | SAME (same numbers, fewer unused channels) | `MeasureDivergence()` unchanged; dye after 120 frames FLIP below 0.002 vs today |
| D4.2 Fewer passes | Obstacles re-downsampled every frame; separate divergence, residual, restrict passes | Pass overhead | Downsample obstacles only when they change; fuse divergence into the first residual; red-black Gauss-Seidel smoothing on Metal (converges about 2x faster per pass than damped Jacobi) | 1.3x to 2x (estimate) | SAME (converged result is the same) | Same as D4.1 |
| D4.3 Sharper advection | Semi-Lagrangian, which blurs | Blur forces a higher resolution to keep detail | MacCormack or BFECC advection, so quarter resolution keeps the detail half resolution has today | Up to 4x by dropping one resolution step (estimate) | LOOK: sharper swirls, a different look | One still at quarter-res sharp vs half-res today, Naman picks |
| D4.4 Frame-rate independent stepping | One step per cook, time assumed 60 fps | A 30 fps render flows at half speed, a 120 fps live view at double | Transport clock and fixed step, as the 3D sims do | 0 (correctness) | LOOK for old patches rendered at non-60 fps; keep old behaviour as a mode | Render at 30 and 60 fps: same flow per second |

### D5. Wind and force fields (new node)

| Item | What is there now | The fix | Expected gain | Quality | The one check |
|---|---|---|---|---|---|
| D5.1 Wind Field node | Wind is constant plus value noise inside Cloth and Particles only | A node that outputs a field: direction, strength, gusts over time, curl-noise turbulence at a scale, optional vortex and attractor shapes. Every sim samples it at its points (cloth, particles, hair, smoke, liquid). A 3D texture on the GPU, evaluated once per step | Huge vs simulating air: a moving noise field costs a texture lookup per point, simulating the air costs a whole 3D fluid | LOOK only where the user chooses it; constant wind reproduces today exactly | Cloth with the old knobs vs the field node set to the same constant wind: identical |
| D5.2 Wind from a real air sim | n/a | Optional: let D6's smoke velocity drive cloth and particles, for shots where the air must react to things | Costs a 3D sim | LOOK | n/a |

Kept from the coordinator's list as is: wind as a moving noise field.

### D6. Smoke, fire, air in 3D (new)

| Item | The fix | Expected gain | Quality | The one check |
|---|---|---|---|---|
| D6.1 Smoke Sim node | 3D Eulerian smoke on Metal: MAC grid, MacCormack advection, buoyancy, vorticity, the same multigrid pressure solve the 2D Fluid uses, in 3D. Outputs a density (and temperature) 3D texture that the existing Volume node ray marches instead of its noise | vs Blender Mantaflow at the same resolution: 10x to 30x (estimate: GPU vs CPU, plus multigrid vs Mantaflow's conjugate gradient) | SAME at the same resolution and steps (it is the same math) | New A/B: a 64^3 plume at frame 60, density slices and a rendered still vs Mantaflow at 64^3 |
| D6.2 Sparse domain | Store only bricks of 8^3 cells that hold smoke or are next to it, the NanoVDB idea, kept on the GPU as a brick table. Dense is fine up to 128^3 (about 100 MB); sparse is for 256^3 and up | 3x to 10x on memory and work for a thin plume (estimate) | SAME (empty cells hold nothing) | Dense vs sparse at 128^3: density difference below 1 % |
| D6.3 Fire | Temperature and fuel fields, burn rate, colour from temperature in the Volume node | small cost | LOOK (new feature) | One still vs Mantaflow fire |
| D6.4 Fp16 fields | Density and temperature in fp16; velocity and pressure fp32 | 1.5x bandwidth (estimate) | SAME within noise | Same as D6.1 |

Kept: sparse grids and multigrid. Improved: reuse the 2D Fluid's multigrid code, which already works; feed the existing Volume node instead of writing a new renderer.

### D7. Liquid in 3D (new)

| Item | The fix | Expected gain | Quality | The one check |
|---|---|---|---|---|
| D7.1 Liquid Sim node | APIC (better than plain FLIP at keeping swirl without noise) on Metal: particles carry velocity, a grid solves pressure, the same multigrid, SDF colliders (D0.4). Sort particles by cell each step with a counting sort (no float atomics, deterministic) | vs Mantaflow FLIP at the same resolution: 10x (estimate) | SAME class of result at the same resolution | New A/B: a dam break at 64^3, the liquid's height at the far wall over time vs Mantaflow |
| D7.2 Surface | Particles to a smooth surface by a narrow-band level set, meshed on the GPU (marching cubes), then the normal material path. Whitewater (spray, foam) as plain particles later | Meshing on GPU: 10x vs CPU meshing (estimate) | LOOK depends on smoothing radius | One still vs Mantaflow's mesh |
| D7.3 Sparse grid | Only bricks near particles, as D6.2 | as D6.2 | SAME | as D6.2 |

Kept: FLIP/APIC on GPU on a sparse grid. Improved: APIC over FLIP.

### D8. Sand, snow, mud, jelly (new)

| Item | The fix | Expected gain | Quality | The one check |
|---|---|---|---|---|
| D8.1 MLS-MPM | One method for all four materials (Hu 2018, MLS-MPM): particles plus a grid, a material picked per particle (sand: Drucker-Prager, snow: Stomakhin 2013, jelly: elastic). Shares the particle sort, grid and colliders with D7 | Blender has no built-in MPM, so the comparison is to Houdini or Taichi demos; real time at 100k to 300k particles is plausible on M2 (estimate) | LOOK (new feature) | Sand column collapse: the final pile's slope angle matches the material's friction angle within 2 degrees (a physics truth, no Blender needed) |

Kept as is. Do last of the new solvers, because it needs D7's machinery.

### D9. Other gaps

| Item | The fix | When |
|---|---|---|
| Hair dynamics | Strands as XPBD chains (D1.2 code), sampled by the wind field, collide with the body's SDF. Fur's gravity droop stays the rest shape | After D1 and D5 |
| Soft bodies with volume | Today a soft solid is cloth plus a pull back to rest. Add a volume constraint (XPBD) so a squashed shape keeps its volume | With D1.2 |
| Fracture | Voronoi split of a mesh into hull pieces, fed to Rigid Bodies (which already treats each connected piece as a body) | After D2.3 |

### D10. One shared core, and sims that affect each other

| Idea | Verdict | Why |
|---|---|---|
| One shared particle and grid core for everything (FleX-style unified particles) | Improve: share the infrastructure (D0.2 kernels, D0.4 colliders, D5 fields, D7's particle sort and grid) but keep separate solvers | One unified solver is a big rewrite and gives a "particle-y" look to cloth and rigid bodies. Shared parts give most of the reuse |
| Two-way coupling (cloth in a liquid, smoke pushing cloth) | Keep, as a later step | With shared fields and SDFs, one-way coupling (smoke wind pushes cloth, cloth is a collider for liquid) is cheap. Full two-way comes after |

### D11. Memory for 8 GB

| Item | The fix | Quality |
|---|---|---|
| Half precision | fp16 for colour, density, temperature, dye, particle velocity. Never for cloth positions, because cloth velocity is a difference of two positions and fp16 would kill small motion | SAME where used; LOOK if used on positions, so it is not |
| Active cells only | Sparse bricks for 3D grids (D6.2, D7.3) | SAME |
| One domain budget | Each sim node reports its GPU bytes; the app warns before a sim would push the machine into swap | SAME |
| Cache budget | D0.1 keeps key states in RAM up to a set size (say 1 GB), oldest dropped first | SAME |

### D12. Neural upscaling

| Idea | Verdict | Why |
|---|---|---|
| Simulate low resolution, let a trained model add detail | Keep for previews only, last in the order, off by default | It can drift from real physics and can flicker. Use only if a still passes the same check as the full-res sim. Cheaper non-neural detail first: wavelet turbulence (Kim 2008) adds small swirls to smoke from the coarse velocity with no training, and is predictable |

---

## 6. Order of work, by gain for effort

| # | Step | Effort | Gain | Quality |
|---|---|---|---|---|
| 1 | S0 ruler and the big cases | small | none, but every later number depends on it | n/a |
| 2 | D0.1 sim cache for cloth and particles (reuse Rigid's snapshots) | small to medium | 10x to 100x on scrubbing and re-renders | SAME |
| 3 | D4.1 and D4.2 2D Fluid texture formats and pass trims | small | 2x to 4x on Fluid | SAME |
| 4 | D1.1 threaded, coloured cloth on the CPU | small to medium | 3x to 5x on big cloth | LOOK, tiny |
| 5 | D2.1 and D2.2 rigid broad phase, sleeping, islands; raise the 256 cap | medium | 10x past 500 bodies, 2x to 10x when settled | SAME / tiny |
| 6 | D0.4 collider SDF | medium | 5x to 20x on collisions; unlocks GPU collisions | LOOK, small |
| 7 | D5.1 Wind Field node | medium | enables wind for every sim without simulating air | SAME by default |
| 8 | D3.1, D3.2, D3.5 particles on Metal compute, fp16 state, no stray readbacks | medium | 1.5x to 5x | SAME |
| 9 | D1.2 XPBD small steps (as a new mode) | medium | 2x to 3x | LOOK, calibrated to Blender |
| 10 | D0.2, D0.3, D1.3 Metal sim core, GPU cloth with GPU normals | large | 10x to 30x on 100k-point cloth | SAME as step 9 |
| 11 | D2.3, D2.4 real contact manifolds, substeps | medium | 1.5x to 3x, and better tilted landings | LOOK, closer to Blender |
| 12 | D6 smoke and fire on Metal, feeding Volume | large | new node; 10x to 30x vs Mantaflow | SAME at equal resolution |
| 13 | D7 APIC liquid with GPU meshing | large | new node; about 10x vs Mantaflow | SAME class |
| 14 | D1.4, D3.4, D9 self-collision, particle collisions, hair, volume, fracture | medium each | quality features | LOOK (new) |
| 15 | D8 MPM sand and snow | large | new node | LOOK (new) |
| 16 | D12 neural or wavelet detail, previews only | medium | preview speed | LOOK, previews only |

### Status, 2026-12-22: steps 1 to 5 built and measured on the M2

Wall ms per simulated second, one run each, `INFINITE_SIMSPEED=1`. "Before" is main at 9d2fd86.

| Case | Before | After | Gain |
|---|---|---|---|
| cloth_small (441 points) | 73 | 71 | 1.0x |
| cloth_100 (10,000 points) | 3,439 | 843 | 4.1x |
| cloth_dense (65k-triangle collider) | 4,909 | 379 | 13x |
| cloth_300 (90,000 points) | 22,305 | 6,966 | 3.2x |
| rb_64 | 68 | 53 | 1.3x |
| rb_250 | 264 | 118 | 2.2x |
| new_rb_1000 | not possible (256 cap) | 359 | new |
| fluid_full | 807 | 391 | 2.1x |
| fluid_half | 378 | 329 | 1.1x |
| pt_100k / pt_1m | 15 / 136 | 17 / 138 | 1.0x |

With `parallelSolve` on (off by default): cloth_100 506 ms (6.8x), cloth_300 2,582 ms (8.6x).

Checks: every ruler case that can run in both builds has the same hash, and the same on one core (not
comparable: new_rb_1000, capped before, and cloth_scrub, where cloth had no cache before).
All 15 Blender A/B scenes give byte-identical tracks in both builds from the same input files. (Blender's
sphere export is not repeatable, so running the tool twice gives different files for cloth_drape,
cloth_drape_stiff and rb_roll; compare on one set of inputs.) `sleeping` and `halfVelocity` stay within
10 % of baseline. `parallelSolve` never starts on the stock A/B cloths (under 2,048 points); on 64 x 64
versions its error is at most 7 % above the normal solve's.

Scrubbing back with the cache on is not bit-exact: up to 1.0 cm off for cloth and 0.13 cm for rigid
against playing straight through (ruler `off_by`).

### Status, 2026-12-23: Metal cloth and particles, wind, smoke, fire, liquid, sand and snow

On `feature/sim-gpu`, M2, one run each. Every new solver is one source run on Metal or, without it, on threads.

| Case | Wall ms per simulated second |
|---|---|
| cloth_100, solver Fast (off by default) | 125 (classic 811 to 828) |
| cloth_dense, solver Fast | about 135 (classic 374) |
| cloth_300, solver Fast | 807 (classic 7,145) |
| pt_100k with a Wind Field / with ground | 64 / 19 |
| smoke_96, fire_96 (64 x 96 x 64) | 341, 343 |
| smoke_160 | 1,374 (slower than real time) |
| liquid_64 (400,000 particles) | 830 to 985 |
| liquid_thick (70,560) | 535 |
| sand_64, snow_64 (70,560) | 669, 676 |

Fast cloth is over the Blender baseline on hammock, swing and drape_stiff, which is why Classic stays the
default. Classic cloth and smoke hashes did not move. The sand node is called Sand (Granular is an audio node).

Render engine, train garden (10.3 M triangles, 1200 x 1488, 64 samples): 85.9 s to 67.0 s, graphics time
73.6 s to 56.0 s, RMSE 0.23 of 255. Final renders put merged copies in one ray tree and drop the trees no ray
enters. 16 samples with the AI cleaner: 25.3 s, RMSE 6.8. `PreferFastIntersection` (macOS 26) changed neither
size nor time on the M2 and was not kept.

Not built: rigid contact manifolds (11), self-collision, particle against mesh collision, hair and fracture (14),
neural detail (16).

Steps 2 to 5 touch only existing code, need no new GPU work, and together cover the cases Naman can use today.

---

## 7. Which ideas keep the result the same, which can change the look

| Keeps the result the same (SAME) | Can change the look (LOOK, needs one still for Naman) |
|---|---|
| Sim cache, GPU data handoff, texture formats, pass trims, broad phase, Metal plumbing, particle compute step, fp16 on colour and density, sparse grids, constant wind through the field node, GPU vs CPU of the same solver | Coloured Gauss-Seidel order (tiny), sleeping (tiny), collider SDF (rounded edges), XPBD small steps (stiffer cloth), real contact manifolds (better landings), sharper fluid advection, curl noise, frame-rate independent 2D fluid, every new node, neural detail |

---

## 8. The coordinator's suggested ideas, checked against the code

| Idea | Verdict | Note |
|---|---|---|
| XPBD cloth on GPU | Keep, improved | CPU threads first; XPBD as a new mode so saved patches keep their look |
| GPU FLIP or APIC liquid on sparse grids | Keep, APIC preferred | No liquid node exists yet |
| Sparse smoke grids plus multigrid pressure | Keep | Multigrid already exists in 2D Fluid; reuse it in 3D. No 3D smoke exists yet; Volume is noise only |
| Wind as a moving noise field | Keep as is | New node; the existing "Wind" node is an instrument |
| MPM for sand, snow and mud | Keep, last | Needs D7's particle and grid machinery |
| One shared particle and grid core with coupling | Improve | Share kernels, colliders and fields; keep separate solvers |
| Half precision and active cells for 8 GB | Keep, with a limit | Not for cloth positions |
| Neural upscaling for previews | Keep, last, off by default | Try wavelet turbulence first |
| New, not on the list | Add | Sim cache (biggest everyday win), collider SDF, 2D Fluid texture formats, rigid broad phase and sleeping, real contact manifolds, readback audit, long-range attachments, frame-rate independent 2D fluid |

---

## 9. Risks

| Risk | What to do |
|---|---|
| Determinism on the GPU | No float atomics in sums; counting sorts; fixed dispatch order. Run `tools/determinism-check.py` on every sim change |
| Old patches change | Every LOOK change ships as a mode; old patches load the classic mode |
| Small cases get slower on the GPU | Keep the CPU path for small sims; pick by size automatically |
| 8 GB swap | D11 budget warning; one heavy job at a time |
| Speed claims | Every number above is an estimate until S0 measures it; record measured numbers in this file as each step lands |

## 10. Where things are

| Thing | Path |
|---|---|
| Cloth, Particle System | `src/nodes/SimulationNodes.h`, `src/nodes/SimulationNodes.cpp` |
| Rigid Bodies | `src/nodes/RigidBodyNode.h`, `.cpp` |
| 2D Fluid | `src/nodes/FluidNode.h`, `.cpp` |
| Ocean, Volume, Feedback 3D, Fur | `src/nodes/OceanNode.*`, `src/nodes/VolumeNode.*`, `src/nodes/GeometryFeedbackNode.*`, `src/core/MeshFur.cpp` |
| Metal device and compute kernels | `src/engine/rhi/MetalDevice.mm`, `src/engine/rhi/Rhi.h` |
| Physics A/B vs Blender | `tools/blender-ab/physics.py`, `blender_physics.py`, `baseline_physics.json` |
| Speed ruler to copy | `tools/blender-ab/speed.py`, `docs/plans/realtime-engine/SPEED_PLAN.md` |
