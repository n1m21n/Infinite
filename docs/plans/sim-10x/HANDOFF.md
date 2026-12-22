# Sim 10x: handoff from the cloud session to the Mac session (2026-12-22)

**Done on the Mac 2026-12-22.** Results: section 6 of PLAN_SIM_10X.md. What follows is the state before that.

Naman asked to pause the cloud work and finish on the Mac. This is where it stopped.

## Branch

- Repo n1m21n/infinite, branch `claude/project-thread-880pka`, one WIP commit on top of main `9d2fd86`.
  The commit hash is in the thread reply and in `git log -1` on the branch.
- Nothing merged, no PR.
- Copies of this file and the plan are on the branch at `docs/plans/sim-10x/HANDOFF.md` and `PLAN_SIM_10X.md`.

## The big warning first

The new code was **never fully built or run**. Every changed .cpp passed a clang `-fsyntax-only` check
on Linux, and that is all. The full Linux build was stopped at about 180 of 608 files when the pause came.
So the first job on the Mac is: build (`scripts/ibuild.py`, one build at a time), then run the checks below.
Expect small compile or link fixes.

## What was measured (the "before", main at 9d2fd86)

Linux cloud box, 4 cores, GL through llvmpipe (software), so the fluid and particle numbers mean nothing
for the M2 GPU. Ruler: `INFINITE_SIMSPEED=1` (new file `src/app/selftest/SimSpeed.cpp`), wall ms per
simulated second, lower is faster:

| Case | Before |
|---|---|
| cloth_small (21 x 21 hammock) | 71 |
| cloth_100 (100 x 100 sheet over a ball, ground) | 4,621 |
| cloth_dense (48 x 48 over a 65k-triangle ball) | 8,757 |
| cloth_300 (300 x 300 over a ball) | 28,382 |
| rb_64 / rb_250 cubes in a walled box | 94 / 409 |
| new_rb_1000 (base lumps everything past 256 into one body) | 372 |
| fluid_full / fluid_half 1024 x 576 (llvmpipe) | 15,542 / 5,400 |
| pt_100k / pt_1m GPU particles (llvmpipe) | 453 / 1,996 |

Blender A/B on the before copy (Blender 4.0.2 on Linux, deer case skipped, no asset): all 15 cases within
10 % of `baseline_physics.json`.

No "after" numbers exist yet.

## What is in the commit, by area

Rule kept everywhere: a change that can alter a result is a new knob, **off by default**, so saved patches
play back exactly as before. Note `BeforeLoadParams` only fires for pre-rev-2 files, so it cannot protect
rev-2 patches; that is why the new knobs default off rather than "on for new nodes".

### Shared (new files)
- `src/nodes/SimThreads.h/.cpp`: a persistent worker pool. `ParallelFor` (independent items only, so any
  split gives the same bits) and `ParallelPhases` (one wake, spin barrier between phases, for coloured
  solves). `INFINITE_SIM_THREADS=n` pins the thread count for A/B. Added to CMakeLists beside SimulationNodes.cpp.
- `src/nodes/SimCache.h`: `SimKeyCache<State>` (keys every 0.25 s in RAM, 256 MB budget per node, thins to
  every other key and doubles spacing when full) and `SimParamHash` (fingerprint of all saved params, to
  clear the cache when a knob moves).
- `src/app/selftest/SimSpeed.cpp` + `Startup.cpp` hook + CMakeLists: the S0 ruler. `INFINITE_SIMSPEED_ONLY=case,...`,
  `INFINITE_SIMSPEED_SET=cloth.parallelSolve=1,rigid.sleeping=1,...`. Prints a hash of every output
  vertex, so "same hash as the before build" means bit-identical.

### Cloth (`SimulationNodes.h/.cpp`), meant to be SAME (bit-identical positions)
- Integrate, collide and ground loops run on all cores via `ParallelFor` (each point independent).
- Collider grid: `unordered_map` of lists replaced by an open-addressed table into a flat triangle list,
  each cell's triangles kept in the old order (so ties pick the same triangle).
- Constraint shares (0 / 0.5 / 1) and "both pinned" worked out once at build. Same float ops, same order;
  zero-share adds kept on purpose (sign of zero).
- `WriteMesh`: normals computed on the solver's own weld (face normals, gathered per point in triangle
  order, all parallel) instead of `MeshOps::RecalculateNormals` re-welding the whole mesh by position every
  frame. Positions identical; normals identical except where two separate cloth points come within
  0.00001 of each other (the old pass would merge those). Check the normals hash in the ruler.
- New knob `useCache` (off): key states, restore on rewind, jump forward onto a key. Scrub result matches
  a straight run up to float rounding of the catch-up, not bit for bit.
- New knob `parallelSolve` (off, LOOK tiny): greedy colouring of stretch and bend links, each set solved
  colour by colour on all cores with `ParallelPhases`.
- Trap: on the M2, clang contracts `a*b - c*d` into FMA. The face-normal expression is written in the same
  shape as Mesh.cpp so it should contract the same way, but only a Mac A/B proves it (Linux x86 has no FMA by default).

### Rigid Bodies (`RigidBodyNode.h/.cpp`)
- SAME: broad phase `CandidatePairs` (sweep along x on padded bounding spheres, pairs sorted back into the
  old i<j order, exact test still in `CollidePair`), and effective masses computed once per step instead
  of every iteration.
- New knob `maxBodies` (int, default 256 = old cap, up to 16000). Changing it rebuilds the bodies.
- New knob `sleeping` (off, LOOK tiny): pairs found first, a sleeping body hit by an awake one wakes,
  bodies still for 0.5 s sleep together as a contact group. Snapshots store stillFor and asleep.

### 2D Fluid (`FluidNode.h/.cpp`), meant to be SAME
- Formats: velocity and divergence RG32F, pressure and curl/residual and coarse levels R32F, obstacles R8
  (they are exactly 0 or 1). Shaders unchanged (they only read the channels kept).
- The second zero pass per coarse level is dropped (the first smoothing writes every cell).
- With no obstacle input the obstacle grids are cleared once, not every frame.
- `GLUtil::EnsureFbo` now picks a matching upload format for R/RG formats; `BenchReport` counts their bytes.
- Needs a Mac check that GL-on-Metal renders to R32F/RG32F/R8 and filters RG32F bilinearly as before.

### Particles (`SimulationNodes.h/.cpp`)
- Step loop moved into `StepFor(dt)` (same behaviour).
- New knob `useCache` (off): CPU path copies the particles; GPU path reads the three state textures back
  at full precision and uploads them on restore, then re-presents. Count and bounds in flight are dropped
  through `mResets`. This is the least sure part: test scrubbing on the GPU path carefully.
- New knob `halfVelocity` (off, LOOK tiny): the velocity+life state texture as RGBA16F. Changing it starts the run over.

### Tools
- `tools/blender-ab/physics.py`: `BLENDER_BIN` env (Linux Blender), and `AB_EXTRA_RIGID` / `AB_EXTRA_CLOTH` /
  `AB_EXTRA_PARTICLES` to add keys to the sim node for a mode A/B, e.g. `AB_EXTRA_CLOTH="b parallelSolve 1"`.

## Checks to run on the Mac, in order

1. Build. Run the ruler on main and on the branch (the ruler file can be copied onto a main worktree; it
   only uses knobs by name). Every non-`new_` case must print the **same hash** on both, with
   `INFINITE_SIM_THREADS=1` and with the default thread count. The cloth `normals=` hash should match too.
2. `tools/blender-ab/physics.py` on main and on the branch: each case's `inf.jsonl` byte-identical, and
   the errors equal to the baselines.
3. Modes, one small A/B each: `AB_EXTRA_CLOTH="b parallelSolve 1"`, `AB_EXTRA_RIGID="b sleeping 1"`,
   `AB_EXTRA_PARTICLES="b halfVelocity 1"`: within 10 % of baseline, and one still for Naman where the
   look can move.
4. Ruler `cloth_scrub` and `rb_scrub` with the caches on: scrub should match a straight run closely.
5. `tools/determinism-check.py` on a cloth patch with threads on: two runs identical.
6. Record the after numbers in the plan (section 9 asks for measured numbers as steps land).

## What is left, in plan order (PLAN_SIM_10X.md section 6)

- Step 1 S0: big cases exist in the ruler; still to add the Blender times for them (S0.3) and the memory column (S0.4).
- Steps 2 to 5 (cache, fluid formats, threaded cloth, rigid broad phase/sleeping/cap): code written, untested.
  Not done inside them: D4.2's red-black smoothing (Metal), rigid islands solved in parallel, the particle readback audit (D3.5).
- Step 6 D0.4 collider SDF, step 7 D5.1 Wind Field node, step 9 D1.2 XPBD mode, step 11 D2.3/D2.4 contact
  manifolds and substeps: not started, all CPU-possible.
- Metal-only, not started: D0.2/D0.3/D1.3 Metal sim core and GPU cloth, D3.1 particle compute, D6 smoke and
  fire, D7 liquid, D8 MPM.

## Other traps

- Editing SimulationNodes.h, RigidBodyNode.h or FluidNode.h rebuilds about 600 files (they come in through
  AppShared.h). Batch header edits.
- The cloud base worktree (`/home/user/infinite-base`) only exists in the cloud and is gone with it.
- Commits go as n1m21n, no Claude or Co-Authored-By lines. Merging waits for Naman's yes.
