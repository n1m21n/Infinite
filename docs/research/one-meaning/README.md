---
title: "One meaning: does the same line of Field give the same number as sound, as a pixel and as a point"
slug: "one-meaning"
status: "pre-registered"
owner: "naman"
date: "2026-12-26"
prior_art: "docs/prior-art/2026-12-26-one-meaning.md"
---

# One meaning

## 1. Problem and execution model

- **Question:** Field promises one language for sound, pictures and shapes. When the same line is run in each place on the same numbers, is the answer the same?
- **Why it matters:** an agent that tests a line where it is cheap (one number, no graphics) and then uses it in a shader or a synth trusts that it means the same there. So does a person who moves a curve from a picture to a sound.
- **Model:** four places work out a line: **number** (once a frame, double, `FieldVM.cpp`), **sound** (each sample, single, `SampleRuntime.h`), **point** (each point of a shape, double, `ElementBackend.cpp`), **pixel** (on the graphics card, single, `GlslBackend.cpp`). All four are read with the command `field.probe`. Nothing of the app has to be changed to measure.

## 2. Definitions

| Term | Meaning |
|---|---|
| line | one expression of three numbers `a`, `b`, `c`, written with the operators and the functions that `field.docs` says work in "all" places and that take and give plain numbers |
| grid | 256 places: `a` and `b` each -4, -3.5 ... 3.5 (exact in every place), `c` one number per line |
| same | two answers at one place of the grid within 0.002, or 0.2 % of the size when that is more; both held to +-60000 first (a picture holds no more); "not a number" equals only itself |
| delicate | a place of the grid where a single-precision rounding step anywhere in the line moves the answer by more than that (found by running the line 12 times in Python with random last-digit errors on every step that is not exact). Not judged, counted |
| refused | the number place answers with an error (root of a negative number, division by zero ...). It says so, so that place is then not compared with it; the other three still have to agree |
| a line agrees | every judged place of the grid gives the same in all places that did not refuse |

Sets, drawn before the first run:

| Set | What | Practice | Held out |
|---|---|---|---|
| random | lines made by `scripts/lines.py`, 2 to 6 steps deep | 300 (seed 1) | 600 (seed 2) |
| written | right-hand sides taken from the kernels that ship with Infinite and from Field nodes in the pieces of the repo, plain numbers only, names replaced by `a`, `b`, `c` | half, by hash of the line | the other half |

## 3. Pre-registered hypotheses and kill criteria

Locked 2026-12-26, before any line was run.

| ID | Hypothesis | Bar | Kill criterion |
|---|---|---|---|
| H1 | The promise is broken where it matters | at least 5 % of the held-out written lines do not agree | under 1 % |
| H2 | A few rules explain it | at most 10 causes explain 90 % of the practice lines that do not agree | under 60 % |
| H3 | It can be repaired | after the repair at least 99 % of the held-out random lines agree, and 99 % of the written ones | under 95 % of either |
| H4 | The repair costs nothing | the shipped picture and sound kernels take at most 3 % longer (median) | over 10 % |
| H5 | It leaves finished work alone | at least 95 % of the shipped kernels give the same picture, sound or shape as before | under 90 % |

Intervals: 95 %, bootstrap over lines. Held-out lines are run once on the app before the repair and once after.

**Seen before registering, by reading the source, not by running:** `mod` by zero, `clamp` with its limits the wrong way round, `sqrt` and `log` of numbers at or under zero and division by zero are written differently in the four places; `field.docs` says `mod` is "always 0..m", which the code does not do for negative numbers. How often a line meets them is not known.

### 3.1 Settled on the first 120 practice lines, before any held-out line was run

- **A line that a place does not accept does not agree.** The definition above did not say. The two parts are always shown apart: accepted everywhere, and the same numbers wherever it is accepted.
- Written lines are also run at `a` and `b` they never meet in their own kernel. `score.py` therefore shows, besides, how many of them differ inside 0..1 only (not a hypothesis).
- 1,698 practice and 1,666 held-out written lines came out of the draw. Many are variations of one another.

- **"Unknown function" is not a refusal.** Two functions compiled as a number and then failed when run. That counts as not accepted.
- **Causes on the practice lines (`causes.py`):** 457 of 1,998 do not agree. Ten causes cover all of them: eight special cases (divided by zero, remainder of zero, root of a negative, log at or under zero, a power without an answer, a result too big for single precision, `clamp` with its limits the wrong way round, the angle of nothing) and functions missing in sound (`round`, `sign`, `step`, `atan2`, `smoothstep`, `mod`, `fmod`) and as a number (`fmod`, `atan2`). H2 is judged on this set as registered.
- **The repair:** one file of rules (`src/core/field/FieldRules.h`) that every place uses, as code or as shader text; the missing functions added. After it 99.0 % of the practice random lines and all 1,698 written ones agree. The 3 left meet numbers so large or so small that single precision loses them.
- **Method locked** here. Held-out lines are run on the repaired app with the scripts as they are at the commit that adds this line.

## 4. Results

Not measured yet.

## 5. Held-out validation

Not measured yet.

## 6. Threats to validity (known in advance)

- Plain numbers only: no vectors, no memory, no noise functions.
- Points of a shape can also be worked out on the graphics card (`ElementGlslBackend.cpp`) and pictures on a Mac by Metal (`MslBackend.cpp`). Neither can be read here.
- One software graphics driver. Real cards round differently and treat "not a number" more loosely.
- The written lines are mostly the owner's.
