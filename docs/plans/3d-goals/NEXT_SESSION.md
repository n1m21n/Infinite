# 3D goals: finish from here

2026-12-23. Covers rendering, simulation, the 3D character and the GitHub check failures. The agent API is a separate
job: `docs/plans/agent-api/START_HERE.md`. Branch: `feature/3d-goals`. Not merged, no pull request.

Read first: this file, `CHARACTER_BASICS.md`, then the top of `docs/project/DECISIONS.md`. `PLAN_3D_GOALS.md` is the
long plan behind it.

## 1. GitHub checks

"Build" run 51171825891 on `feature/sim-gpu` failed on two things.

| Failure | Fix on this branch | Checked |
|---|---|---|
| Node help missing in 5 languages | 10 texts translated in each | `preflight.py --fast` passes. No native speaker has read them |
| Linux (clang): `--describe` ran over 10 minutes | Simulations stand still and the cards are not painted during a listing. 76 s to 20 s on the M2, same answer | Not yet on Linux |
| View > Paste in the 2D View had no command listed | Mapped to `view2d.act` | parity check passes |

**Next:** read the Build result for this branch. If the listing is still slow on Linux, the rest of the time is node
bodies: Terrain rebuilds and the Walker's skin.
`main` had a failed Build of its own (run 51158030697, 2026-12-22). Its cause was not found; do not assume it is the same.

## 2. Rendering

| Item | State | Next step |
|---|---|---|
| 10x engine | Merged into `main` by the owner's other work. Train garden 1200x1488, 64 samples: about 60 s (105 s at first) | - |
| Skipping faint shadow rays | Tried, no gain, removed | Do not retry as it was |
| `light follows` (bounce light that follows change) | Built, off by default. Settles in 28 frames or fewer | Does not cover fog or the ordinary raster path |
| Forests | 1,600 trees: 163 to 38 ms a frame with `lighter far copies`, off by default | Picture difference is FLIP .050; the goal is .01. Needs a smoother swap between near and far trees |
| Mesh colours, loose points | Drawn by the Metal engine; on for new renders, off in old patches | Vulkan has neither the colours nor the tint |
| Animated foliage, final Blender comparison for landscapes (L6 and section 6.4 of the plan) | Not confirmed done | Check against the plan first |

## 3. Simulation

| Item | State | Next step |
|---|---|---|
| Cloth, Wind Field, Smoke, Liquid, Sand | Built | - |
| Particle System collider | Built | - |
| Sand drawn live | 30 frames a second in the test scene: 19 ms sand, 14 ms drawing | Faster grain solve if 60 is wanted |
| Walker and Rigid Bodies | Push each other. 4 kg flies ahead, 300 kg stays put | - |
| Walker with wind, water, cloth, sand | **Not built** | Give the figure's limbs (`ISimLimbs`, `src/nodes/SimLimbs.h`) to those solvers and feel the force back |

## 4. The 3D character

Built: one skin, face, hands, eyes; leg muscles and reflexes; walking on any wired ground; styles and speeds; pushing boxes.

What it is not: a neural network. It blends tuned walks. Getting up is posed. Arms are drawn, not simulated.

| Ground (6 starts, 12 s) | Still standing |
|---|---|
| Flat | 6 |
| 6 degrees up | 3 |
| 4 degrees sideways | 1 |
| Rolling | 1 |
| Kerbs, rubble, stairs | 0 |

Next, in order (steps of `CHARACTER_BASICS.md`):

1. **Step 3:** one set of leg numbers for all ground. Tune on mixed random ground, with the height ahead of each foot as an
   input. Hand corrections on top of the tuned reflexes were tried three ways and made it worse.
   **The owner has to say yes to any training run first.**
2. **Steps 5 and 6:** arms as real bones (reach, push, lean), then getting up from the same basics.
3. **Step 7:** goes to things near it, tries them, walks round what will not move.
4. Wind and water on the figure (table 3).

Proof at the end: one world it was never tuned on, falls counted over 20 starts, and a clip.

## 5. Limits that hold

- 8 GB Mac: one heavy job at a time. Training: 2 cores, at most 10 minutes, started by hand, nothing queued.
- Build only with `python3 scripts/ibuild.py build --mode bench`. Do not edit sources while it runs.
- Old patches keep their exact look: a new option loads off below file revision 3. Check: `INFINITE_LEGACYLOADTEST=1`.
- After adding a node, input or control: `scripts/node_vocab.py`, then the four lists in `docs/api`.
- No merge, pull request or release without the owner. Few tests: build first, check once at the end.

## 6. Not checked

- Linux and Windows compile of anything after `7ba83894f`, including the no-screen server (`OffscreenGl.cpp`).
- Interface reference pictures (UI goldens) after the new nodes.
- Loose points on Vulkan.

## 7. For the owner

- Patents near this work, seen only in search summaries: US 12,437,371, US 12,423,905, EP 4589545. Whether a lawyer reads
  them is the owner's call. The skin's fold correction in `src/core/Figure.cpp` has not been checked against patents.
