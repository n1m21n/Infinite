---
title: "One meaning: does the same line of Field give the same number as sound, as a pixel and as a point"
slug: "one-meaning"
status: "validated"
owner: "naman"
date: "2026-12-26"
commit_sha: "8d71c56ed9c4cff276967d9fa25ab9fa84040732"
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

**In short:** the promise was broken. One in eight held-out lines taken from real kernels did not agree in all four places, and most of made-up lines did not. The reasons are few and dull: what to do when arithmetic has no answer was decided four times, and sound lacked seven functions that the manual says work everywhere. With one set of rules used by all four places every real line agrees, and no shipped kernel changed. Lines made up at random still miss the bar (97.0 %, asked 99), and sound kernels cost about 7 % more.

| Practice | Before | After |
|---|---|---|
| random lines that agree (300) | 23.3 % | 99.0 % |
| written lines that agree (1,698) | 86.6 % | 100 % |

## 5. Held-out validation

| Lines that agree (95 %) | Before | After |
|---|---|---|
| random (600) | 22.2 % (18.8 to 25.7) | 97.0 % (95.5 to 98.3) |
| written (1,666) | 87.2 % (85.6 to 88.7) | 100 % (1,666 of 1,666) |

| ID | Measured | By the registered bar | What it is worth |
|---|---|---|---|
| H1 | 12.8 % of written lines do not agree | met | **Supported.** 10.1 % give other numbers and 2.7 % are not accepted by sound. With `a` and `b` kept inside 0..1 it is 9.8 % |
| H2 | ten causes explain 457 of 457 on the practice lines | met | Supported |
| H3 | random 97.0 %, written 100 % | **random lines miss the 99 % bar**, above the kill line of 95 | Half. See 5.1 |
| H4 | pictures and sound together 3.6 % longer (1.2 to 4.7) | **bar of 3 % missed**, not killed | Pictures cost nothing (0.999). Sound kernels by themselves cost 7.1 % more (4.7 to 10.3), the price of the checks on every sample |
| H5 | 132 of 132 shipped kernels give exactly the same numbers | met | Supported. The same reading does tell the two apps apart on a line that divides by zero |

### 5.1 The 18 random lines left

13 differ only in the picture and 5 between single and double precision: a remainder of a very large number, a power that is almost nothing or almost too big. One of the 18 differs inside 0..1. The bar was set too high for places that hold numbers in different precision, but it was set before, so it counts as missed.

### 5.2 For agents

- A plain line of Field may now be tried where it is cheap (`field.probe` with `kind: number`) and used as sound, picture or shape. Before this repair that was wrong for about one real line in eight.
- Dividing by zero, the root of a negative and a remainder of zero give 0 everywhere but in the number place, which says so with an error. `docs/field/MANUAL.md`, "Where arithmetic has no answer".

## 6. Threats to validity (known in advance)

- Plain numbers only: no vectors, no memory, no noise functions.
- Points of a shape can also be worked out on the graphics card (`ElementGlslBackend.cpp`) and pictures on a Mac by Metal (`MslBackend.cpp`). Neither can be read here.
- One software graphics driver. Real cards round differently and treat "not a number" more loosely.
- The written lines are mostly the owner's.
- Known and not repaired: `x /= 0` keeps `x` for the points of a shape and gives 0 in a picture. No line here has the form.

## 8. Second round: what a reviewer would ask

Registered 2026-12-26, after the results above and before any line, driver or place of this round was run on a set. The bars above and their verdicts stay as they are.

| Gap in the first round | What this round does |
|---|---|
| The written lines are mostly the owner's | **Others' lines:** right-hand sides from MilkDrop presets (music), the Kodi Shadertoy shaders (picture) and the Faust libraries (sound), three packages of Ubuntu 24.04. `scripts/others.py` puts them into Field's spelling. One file is one source. An eighth of the files, by hash, is for practice: 495 lines from 58 files. Held out: 2,106 lines from 257 files (1,549 music, 197 picture, 360 sound) |
| Four of the five places | **Graphics points:** the points of a shape as Field Modifier works them out on the graphics card, read with `field.probe ... "on": "graphics"`, new for this |
| One graphics driver | **softpipe**, Mesa's other software driver. It shares the front end with llvmpipe and nothing of the part that does the arithmetic |
| Lines run at values they may never meet | **Home values:** each scalar line of the shipped kernels is run at 16 sets of values that its own kernel gives it, read by stopping the kernel at that line |
| Lines counted as if they were independent | intervals by drawing sources, not lines |

| ID | Hypothesis | Bar | Kill criterion |
|---|---|---|---|
| R1 | It is not only this owner's lines | on the app before, at least 5 % of the held-out others' lines do not agree in the four places | under 1 % |
| R2 | The repair carries over to them | on the app after, at least 99 % agree in the four places | under 95 % |
| R3 | It holds in the place nobody had looked at | on the app after, at least 99 % of the held-out written and others' lines agree in all five places | under 95 % |
| R4 | It does not hang on one driver | the same with softpipe, all five places | under 95 % |
| R5 | It matters at the values lines really meet | on the app before, at least 2 % of the scalar lines of the shipped kernels do not agree at their home values once moved to the other three places of the four | under 0.5 % |

- "Agree", "same" and "delicate" are as in section 2. R5 uses the 16 sets of values in place of the grid.
- Before: `fc2b0a21`. After: the commit that adds this section or a later one with the same `src/core/field`. If practice lines show a fault in the engine it is repaired before the held-out lines are run, and said here.
- **Seen before registering:** the number of lines, about twenty practice lines by eye, and seven lines typed by hand that agreed in the fifth place. H5 above also counts as a hint against R5: no shipped kernel changed when the rules did, so in the place where it lives no kernel met a case without an answer.

### 8.1 Settled on the practice lines

- 495 lines by other people: 88.5 % agree on the app before (80 to 95, drawing sources), all 495 on the app after, in all five places, with llvmpipe and with softpipe. No fault to repair was found, so the engine stays as it was at registration.
- Where the reading of the graphics points put "not a number", the number is moved out of range inside the kernel and read back as such, as for sound.
- **R5** (`scripts/home.py`). 81 lines of 11 practice kernels could be read. A line is left out when it stands before the declarations, when what it reads is a vector, or when it reads more than three numbers. For the sound place the 16 sets go in as controls, for the number place written out, because 16 sets at once are more than those places have room for; before that was seen, "no room" had wrongly counted as a refusal.
- What the practice lines show already: at home values the *numbers* hardly ever differ (1 of 81). What fails is a function that sound does not have (13 of 81). R5 counts both, as registered; the two are shown apart. **R5 locked** here.
- **Method locked** here for R1 to R4. The app after is `m3`, built from the commit that registers this round.

### 8.2 Results

| ID | Measured (95 %, drawing sources) | By the registered bar | What it is worth |
|---|---|---|---|
| R1 | 12.7 % of 2,106 outside lines do not agree before (9.9 to 15.7): music 5 %, picture 36 %, sound 33 % | met | **Supported.** The first round's 12.8 % is not a habit of this owner |
| R2 | after: 2,105 of 2,106 in four places (99.95 %) | met | **Supported.** The one left is `mod(a, 0.05)` on multiples of 0.05: a last digit decides between 0 and 0.05 |
| R3 | after, five places: 1,666 of 1,666 written and 2,105 of 2,106 outside lines | met | **Supported.** The rules had been put into the fifth place too, but it had never been read |
| R4 | with softpipe, five places: 1,666 of 1,666 written and 2,105 of 2,106 outside lines. The one left is the same line as in R2 | met | **Supported** for a second software driver. It says nothing about a real graphics card |
| R5 | before: 94 of 622 lines of 91 kernels, 15.1 % (8.1 to 23.6); after: none | met | **Supported, with a catch.** All 94 fail because sound lacks a function. Only 5 give other numbers, all `atan2(a, b)`. For a finished kernel the fault was a line that would not run elsewhere, seldom a silent difference |

168 of 790 lines could not be read in place (vectors, lines before the declarations, no room left in the sound machine) and are left out.

`MAC_STEPS.md` repeats the held-out plain lines on a Mac with the released 2.5.0. Run on 29 December against 2.5.0 built for Linux, it gave the figures of 5 and 8.2 for the four places: 1,666 of 1,666 shipped and 2,105 of 2,106 outside lines.

### 8.3 The paper

`paper/paper.pdf`, written from `data/` by `scripts/build_tables.py`. Before it can go to a venue:

| Still missing | Who or what can close it |
|---|---|
| A real graphics card | the owner, with `MAC_STEPS.md` (OpenGL on a Mac). Metal is not reachable from a released app |
| Someone from outside who repeats the quick check and reads the claims against the data | a person |
| Author line, and a sentence on how AI tools were used, which most venues ask for | the owner |
| The venue's own template, a fixed archive with a DOI | when a venue is chosen; both are the owner's step |
| The figures quoted from Zahid et al. and the wording of two other sources read at the source again | arXiv and publisher sites are blocked here, see 10 |
| Whether audio's 7 % can be won back | not tried; it changes no claim |

## 9. Third round: vectors and noise

Registered 2026-12-29, before any line of this round was run in any place.

| Gap | What this round does |
|---|---|
| No line used a vector | **vector** lines: made-up lines that build vectors from `a`, `b`, `c` and bring them back to one number (`length`, `dot`, `distance`, over `vec3`, `normalize`, `cross`) |
| No line used noise over space | **noise** lines: made-up lines around one of `noise3`, `noise4`, `fbm`, `wave`, `checker`, `gradient`, `white`, `brick`, `voronoi3` |

- 100 of each to practise on (seed 3), 300 of each held out (seed 4): `scripts/lines3.py`, `data/lines3.json`.
- Five places, the app after the repair, llvmpipe. "Agree" and "same" as in section 2.
- **Delicate** cannot be worked out in Python for noise. Here a place of the grid is delicate when moving `a` and `b` by one part in ten million, each way, moves the answer of the number place by more than the tolerance.
- **Not covered, and why:** memory between samples (`state`, `delay`) means "a sample ago" in sound and "a frame ago" elsewhere, so there is no one right answer to compare. `rand`, `noise` and `sh` run on the clock, which the places do not share.
- If practice lines show a fault it is reported and **not** repaired in this round: the round asks what the engine that was measured does.

| ID | Hypothesis | Bar on held-out lines | Kill criterion |
|---|---|---|---|
| R6 | A line with vectors means the same in all five places | at least 99 % agree | under 95 % |
| R7 | A line with noise over space means the same in all five places | at least 99 % agree | under 95 % |

**Seen before registering:** the names of the functions in `field.docs`, which says all of them work in "all" places. None was run for this study.

### 9.1 Settled on the practice lines, before any held-out line

- **Delicate** is found with the point place, not the number place: the number place does not run vector lines at all.
- 200 practice lines, five places: none is accepted everywhere. Sound refuses all 200 (no vector functions, no noise over space) and the number place refuses every line with a vector function, against `field.docs`, which says "all". Where a place does accept, the numbers agree on 199 of 200. Not repaired in this round, as registered.
- Since "agree" asks that every place accept the line, both bars will almost surely be missed. They stay. Shown beside them, as before: same numbers wherever a line is accepted.
- **Method locked** here.

### 9.2 Results

| ID | Measured (600 held-out lines, five places) | By the registered bar | What it is worth |
|---|---|---|---|
| R6 | 0 of 300 vector lines agree | **killed** (under 95 %) | **Not supported.** Sound has no vector functions, the number place neither. Where a place accepts a line, 299 of 300 give the same numbers |
| R7 | 0 of 300 noise lines agree | **killed** | **Not supported.** Sound has no noise over space; the number place refuses 113 lines, those that build the position with vector functions. Where accepted, 299 of 300 give the same numbers |

The claim of this study therefore holds for lines of **plain numbers**, which is what rounds 1 and 2 measured, and not for Field as a whole. `field.docs` said "all" for these functions; after the round it says where each runs.

**The one line in each set that differed** gave 0 as a pixel and the right number elsewhere. Both use only `c`. A pixel kernel's line that does not depend on the pixel is worked out once a frame on the processor, and that calculator knew about 20 functions and answered 0 for every other one: `fract`, `step`, `smoothstep`, `tanh`, `atan2`, `rand`, `noise`, `length`, `dot`, noise over space and more. It also never ran an `if`. No error was shown. Two presets that ship were wrong for it: Lens Dirt + Flare drew no flare, and the `every` control of Game of Life did nothing. It is older than this study (`fc2b0a21` has it) and is **repaired** on this branch (`FieldIR.cpp`, `FieldPixelNode.cpp`; test in `tests/headless/field/test_one_meaning.py`). Of 45 shipped pixel kernels 43 give the same picture as before the repair; the two others are those two.

**Why rounds 1 to 3 did not find it earlier:** every line of the grid reads `a` or `b`, which differ from pixel to pixel, so the once-a-frame path never ran. Two lines of round 3 happened to use `c` alone.

## 10. References checked (2026-12-29)

Publisher sites and arXiv cannot be opened from this machine, so each reference was checked through web search results, not by reading the source again.

| Reference | Confirmed by search | Not confirmed today |
|---|---|---|
| Monniaux 2008 | journal, volume, issue, article number, DOI | |
| Donaldson et al. 2017 | authors, venue, article number, DOI; that the language leaves floating point open and that variants of a shader are compared | |
| Zahid et al. 2024 | authors, venue, pages, DOI; `fmod` as a cause in a summary by others | "1 %" and "9 %": read from arXiv on 26 December, not re-read |
| GLSL 4.60 and its function pages | all five undefined cases | |
| ChuGL, NIME 2024 | authors (first author is Andrew Zhu Aday, corrected), pages | the description of its design beyond the abstract |
| Gibber, MM 2014 | authors, venue, DOI | that shaders are written in GLSL comes from its user manual |
| Varity, IPDPS 2020 (added) | title, author, venue, pages | no DOI found |
