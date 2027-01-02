# Infinite Production & Artist Workflow Safety Standard

Every optimization, refactor, or feature in Infinite must preserve **real-world artist workflows** across music production, 3D modeling/sculpting, visual compositing, and live performance — under every permutation of knob moves, plugin open/close cycles, preset loads, undo/redo, and multi-instance sessions.

**Fast code that clicks, freezes a knob, leaks across instances, or crashes when an artist closes a plugin window is a bug, not an optimization.**

---

## 1. Music Producer & Audio Safety

1. **Never pause, freeze, or drop live parameter changes.**
   - Any settled-block fast path MUST check `ParamMailbox::IsSettled(slot)` (which verifies `primed && remaining == 0 && !hasPending && mTarget.load(acquire) == seen`).
   - The instant a user turns a knob, triggers automation, loads a preset, or switches a mode, the kernel must drop straight into the exact per-sample ramp path.
2. **Bypass and toggle transitions must be glitch-free.**
   - When skipping an identity/bypass stage (e.g., an off EQ band), keep its filter history (`x1/x2/y1/y2` or `z1/z2`) synchronized at its **exact position in the signal chain** so turning the band back on mid-audio never injects stale or out-of-order samples.
3. **Plugin & node open / close / reopen / multi-instance isolation.**
   - Never store per-instance audio state in `static` or `thread_local` variables.
   - `thread_local` scratch workspaces (e.g., FFT buffers) are allowed **only** if overwritten before read within a single call and never assumed to survive across calls or instances.
   - Closing a plugin UI, deleting a node, or running 16+ instances of the same synth/effect in parallel must never affect any sibling instance.
4. **Device & session changes (`PrepareToPlay` / `Reset`).**
   - Every cached coefficient, delay-line length, latency value, or lookup table that depends on `sampleRate`, `maxBlockSize`, or channel count MUST be recomputed in `PrepareToPlay()` and cleared cleanly in `Reset()`.
   - `Set*()` methods called before `Prepare()` (or `Prepare()` called before `Set*()`) must both produce valid state with zero out-of-bounds reads.
5. **Audio-thread real-time contract.**
   - Zero heap allocations (`new`, `std::vector` growth), zero locks/mutexes, zero file/network I/O, and zero unbounded loops in `ProcessBlock` / `Process`.
   - Protect recursive filters and feedback loops against denormals, NaN, and Inf (`FlushDenormal`, stability clamping, finite checks).

---

## 2. 3D Artist, Sculpt & Geometry Safety

1. **Topology, winding, and seams stay exact.**
   - Geometry optimizations (weld maps, adjacency CSR, BVH, decimation, subdivision, bevel, solidify, sculpt topology) must preserve vertex/face hashes, normal orientation, UV seams, and symmetry behavior.
2. **Survive messy real-world artist meshes.**
   - Handle empty meshes, single triangles, non-manifold edges, degenerate zero-area faces, and open boundaries without division by zero, infinite loops, or out-of-bounds indexing.
3. **Interactive undo/redo and live edits.**
   - Never mutate shared base geometry in place when an undo snapshot or live modifier chain expects immutability.

---

## 3. Visual Artist, Compositing & Field Safety

1. **Resolution, frame-rate, and format changes.**
   - Changing project resolution, aspect ratio, or playback speed mid-session must reallocate/recompute cleanly with no stale buffer pointers or visual artifacts.
2. **Deterministic export & A/V sync.**
   - Headless/offline renders and real-time playback must stay in sync and deterministic for the same seed and timeline state.
3. **Hot-reload without breaking playback.**
   - Editing Field code, shaders, or presets live must fail gracefully on syntax/runtime errors and never crash or stall the audio/render threads.

---

## 4. C++ Memory, Lifecycle & Optimization Safety

1. **Never cache raw pointers to `std::vector::data()` as class members.**
   - Always call `.data()` locally inside the hot function; caching raw pointers inside a class creates dangling-pointer crashes if the object is copied, moved, or stored in a resizing container.
2. **SIMD padding and bounds safety.**
   - Any SIMD load/store that reads ahead or strided (e.g., 4-wide or 8-wide FIR/FFT/modal loops) must have explicit buffer padding and pass **AddressSanitizer + UndefinedBehaviorSanitizer (`-fsanitize=address,undefined`)**.
3. **Honest accuracy bounds.**
   - Prefer **bit-exact (`0.00e+00`)** optimizations. When using fast math approximations (e.g., IEEE-754 `log2`/`pow2`, polynomial `sin`/`exp`), verify worst-case error against a golden reference and confirm it is well below perceptual/numerical thresholds across the full valid input domain (including silence, full scale, and extreme parameter corners).
4. **No silent behavioral shortcuts.**
   - Never skip a real feature, meter update, latency report, or state update just to win a microbenchmark.

---

## 5. Mandatory Pre-Merge Safety Gate

Before committing or pushing any performance or engine change:

- [ ] **Object lifecycle check**: No cached raw pointers to `std::vector::data()`, no cross-instance mutable `static`/`thread_local` state, safe under copy/move/destroy/reopen.
- [ ] **Parameter & bypass check**: Verified live knob moves, automation ramps, preset loads, and bypass on/off transitions do not freeze, click, or read stale state.
- [ ] **Sanitizers & warnings**: Compiled with `-Wall -Wextra -Wswitch` (0 warnings) and tested under `-fsanitize=address,undefined` (0 errors).
- [ ] **Golden regression check**: Verified output against baseline reference (bit-exact or explicitly documented bounded tolerance).
- [ ] **Repo preflight**: `python3 tools/ci/preflight.py --fast` passes 100%.
- [ ] **Honest reporting**: Explicitly state what was checked and what was not checked (e.g., full GUI build, live listening test).
