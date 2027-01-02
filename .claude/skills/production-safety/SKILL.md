---
name: production-safety
description: Audit audio, 3D, visual, and engine changes against real-world artist workflows (plugin close/reopen, live automation, bypass toggles, multi-instance isolation, copy/move lifecycle, SIMD bounds). Use before merging any optimization, DSP kernel edit, or engine refactor.
---

# Production & Artist Workflow Safety Audit

## When to use (full scope)

Use this skill before committing or pushing any change to:
- Audio DSP kernels, synths, effects, oversamplers, spatializers, or `ParamMailbox` consumers
- 3D mesh ops, sculpt, BVH, modal solvers, or geometry modifiers
- Visual/compositing pipelines, Field runtime/compiler, or export paths
- Any optimization batch, SIMD rewrite, caching fast path, or lifecycle refactor

The standing rules live in repo-root [`SAFETY.md`](../../../SAFETY.md).

---

## Step-by-Step Audit Procedure

### 1. Lifecycle & Memory Ownership Check
Inspect every modified struct/class:
- Are there any raw pointer members (`T*`) pointing into a `std::vector` or sibling member? **Forbidden** — call `.data()` locally inside the hot function so copy/move/teardown can never dangle.
- Are there any new `static` or `thread_local` mutable variables? Verify they never hold per-instance state across calls or across multiple open instances/plugins.
- Check `Prepare()` / `Reset()` / `Set*()` call-order independence: does calling `Set*()` before `Prepare()` or calling `Prepare()` twice (sample-rate change) stay valid?

### 2. Live Music Production & Artist Workflow Check
For every audio/DSP change:
- **Live automation & knob turns**: If a settled-block fast path was added, confirm it checks `ParamMailbox::IsSettled(slot)` for *every* hoisted slot and falls back immediately to the per-sample ramp path when any slot is ramping or has a pending target.
- **Bypass / mute / toggle mid-audio**: If bypassed stages are skipped, verify filter history (`x1/x2/y1/y2` or `z1/z2`) is kept in sync at that stage's exact position in the chain so re-enabling mid-song never clicks.
- **Plugin open/close & multi-instance**: Confirm closing a plugin UI, deleting a node, or running multiple instances simultaneously cannot corrupt shared state.
- **Audio-thread purity**: Zero allocations, locks, or I/O in `ProcessBlock` / `Process`; denormal/NaN/Inf guards intact.

For every 3D / visual / Field change:
- **Messy artist inputs**: Verify empty meshes, degenerate faces, zero-radius brushes, extreme aspect ratios, or live code syntax errors fail cleanly without crashes or NaNs.
- **Determinism & undo safety**: Verify topology/winding hashes match baseline and base data is never mutated in place behind undo snapshots.

### 3. Verification Gate
Run all applicable checks before committing:
1. Compile modified units with `-Wall -Wextra -Wswitch` (0 warnings).
2. Run golden-output regression check against baseline (prefer bit-exact `0.00e+00`; document any bounded fast-math tolerance explicitly).
3. Run under `-fsanitize=address,undefined` (0 ASan/UBSan findings, especially on SIMD loads/stores and ring-buffer indexing).
4. Run `python3 tools/ci/preflight.py --fast` (all checks PASS).
5. Report honestly what was checked and what was not checked (e.g., full GUI build, live listening/visual test).
