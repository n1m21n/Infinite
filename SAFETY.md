# Infinite Safety Standard: protect the user's work

**Applies to every Infinite task, by every person and agent, in every department:** engine, UI, plugins, bridges, CLI/MCP, website, docs, films, releases, testing and cleanup.

**Protects everyone who uses Infinite:** music producers, sound designers, artists, 3D artists, visual artists, audio-visual performers, and anyone else.

---

## 0. The rule above all others

**Never hurt a user's workflow, or take away something they need to do, to reach a goal.**

A goal is anything: speed, smaller size, cleaner code, a passing test, a deadline, a release, a benchmark.

Without the owner's yes, no change may:

- remove, disable, limit or hide something a user can do today;
- change how an existing project sounds, looks or behaves;
- lower quality (audio, picture, export) to gain speed;
- interrupt a session: stop playback, freeze the screen, steal focus, close a window, quit the app;
- delete or overwrite the user's files, projects, presets, samples or renders.

**If a goal can only be reached by doing one of these, stop and ask.** Say what the user loses, what is gained, and what the other way would be.

Fixing a bug or a crash is allowed to change the broken behaviour. Say so in the report.

**Fast code that clicks, freezes a knob, leaks across instances, or crashes when an artist closes a plugin window is a bug, not an optimization.**

---

## 1. Saved work

1. Old projects, patches and presets open, and sound and look the same. If a node or parameter is renamed, split or replaced, migrate it on load.
2. MIDI mappings, automation, modulation bindings and cables survive the change.
3. Saving never leaves a half-written file in place of a good one.
4. Undo and redo still work for everything they worked for before.

---

## 2. Music producers and sound designers

1. **Live parameter changes are never frozen or dropped.**
   - A settled-block fast path checks `ParamMailbox::IsSettled(slot)` for every value it hoists.
   - A knob, automation, preset load or mode switch must be heard no later than the next audio block, on the per-sample ramp path.
2. **Bypass and toggles do not click.** A skipped stage (for example an off EQ band) keeps its filter history in step at its exact position in the chain.
3. **Instances are isolated.**
   - No per-instance audio state in `static` or `thread_local` variables.
   - `thread_local` scratch or caches are allowed only if they cannot change the result: overwritten or validated before use.
   - Closing a UI, deleting a node, or running 16+ copies never affects a sibling.
4. **Device and session changes.** Anything depending on sample rate, block size or channel count is recomputed in `PrepareToPlay()` and cleared in `Reset()`. `Set*()` before or after prepare are both valid.
5. **Audio-thread contract.** In `ProcessBlock` / `Process`: no allocation (including a `thread_local` vector growing), no locks, no file or network I/O, no unbounded loops. Guard recursive filters and feedback against denormals, NaN and Inf.

---

## 3. Live performers

1. No new stall on anything done mid-set: loading a preset, adding a node, switching a scene, resizing the output.
2. The output window and audio keep running when a panel, dialog or plugin window opens or closes.
3. No surprise pop-ups, update prompts or network waits during playback.
4. Unplugging or changing an audio device, MIDI controller or display does not crash or lose the mapping.
5. Inside a DAW (VST3/AU): host automation, state restore and offline bounce keep working.

---

## 4. 3D artists

1. Geometry changes (weld, adjacency, BVH, decimation, subdivision, bevel, solidify, sculpt) keep vertex and face results, normals, UV seams and symmetry.
2. Messy meshes do not crash: empty, single triangle, non-manifold, zero-area faces, open edges.
3. Never change shared base geometry in place when undo or a live modifier chain expects it unchanged.

---

## 5. Visual and audio-visual artists

1. Changing resolution, aspect, frame rate or playback speed mid-session rebuilds cleanly, with no stale buffers or artefacts.
2. Same seed and timeline give the same render, and offline export stays in sync with playback.
3. A syntax or runtime error in Field code, a shader or a preset fails gracefully and never stalls audio or rendering.

---

## 6. Memory and optimization

1. Do not keep a pointer into a container that can resize, copy or move (no cached `std::vector::data()` members). Take it inside the hot function.
2. SIMD that reads ahead or by stride needs buffer padding or a scalar tail.
3. Prefer bit-exact optimizations. For fast-math approximations, measure worst-case error against a reference across the whole input range, including silence, full scale and extreme settings.
4. Never skip a feature, meter, latency report or state update to win a benchmark.

---

## 7. The other departments

| Work | Safety means |
|---|---|
| Release and packaging | Updating keeps the user's settings and projects, and the old version stays downloadable |
| Plugins and bridges | A host's saved session still loads |
| CLI, MCP and agents | Existing commands and flags keep working; an agent never overwrites or interrupts a user's open work unasked |
| Website and docs | Existing links and downloads keep working; docs claim only what the app does |
| Testing and cleanup | Never close the owner's running app, change system volume, or delete a file something still uses |

---

## 8. Before committing or pushing

Do the rows that match what you changed.

| If you changed | Check |
|---|---|
| Anything | Section 0: nothing removed, limited or changed for the user. `python3 tools/ci/preflight.py --fast` passes (static checks only, it does not prove behaviour) |
| C++ | No new compiler warnings. CI's ASan+UBSan and real-time sanitizer jobs pass before merge or release (Linux, so macOS-only code needs its own test) |
| Audio DSP | Output matches the baseline (bit-exact, or a stated tolerance); knob moves, automation, preset loads and bypass toggles tried |
| Geometry or visuals | Output matches the baseline; a messy input tried |
| Save format, nodes or parameters | An old project opens and behaves the same |

**Report honestly:** what was checked, what was not, and anything a user could notice.
