---
title: "Same twice: does one piece give the same sound, picture and 3D every time"
slug: "same-twice"
status: "pre-registered"
owner: "naman"
date: "2026-12-24"
prior_art: "docs/prior-art/2026-12-24-same-twice.md"
---

# Same twice

## 1. Problem and execution model

- **Question:** the same patch text is played from its start again. Does every output give exactly the same samples, pixels and points, and does the usual test (render it twice, compare) notice when it does not?
- **Why it matters:** a receipt, a regression test, a render farm and an agent comparing two edits all assume that a difference in the output comes from a difference in the patch.
- **Model:** a no-window session opens the text and measures two seconds of it on the piece's own clock: each output's sound samples, its picture at five moments and its 3D points at five moments, each reduced to a hash (`proof.make`).

## 2. Definitions

| Term | Meaning |
|---|---|
| quiet | no more runs at once than the machine has cores, each on one graphics thread |
| reference | a fresh process on a quiet machine |
| again | a second fresh process on a quiet machine: the usual test |
| used | a process that first opened and played another patch (the next one in the list) |
| busy | a fresh process while eight extra processes keep every core working |
| other path | a fresh process on another graphics code path (Mesa's software renderer with 128-bit vectors) |
| same | every hash of every output equals the reference |
| close | not the same, but every number is within what `proof.check` allows between two machines (0.5 dB and the like, `kDbSlack`, `kColourSlack`, `kSizeSlack` in `src/app/graph/ApiProof.cpp`) |

## 3. Pre-registered hypotheses and kill criteria

Locked 2026-12-24, before any run of this study. Patches: at first the split of `docs/research/proof-of-done/data/corpus.json` (26 to debug on, 44 held out), changed before the first row, see 3.1. Engine changes come from the practice set only. The held-out set is measured on the engine as it is before those changes and after them.

| ID | Hypothesis | Bar on held-out patches | Kill criterion |
|---|---|---|---|
| H1 | The documented promise holds for the usual test | `again` is the same for at least 95 % | under 90 % |
| H2 | The usual test misses real differences | at least 10 % of the patches that pass `again` are not the same when `used` or `busy` | under 2 % |
| H3 | A few causes explain it | on the 26, at most 5 causes in the engine cover 80 % of the patches that differ | more than 10 |
| H4 | Fixing those causes carries over | after the fixes `again`, `used` and `busy` are all the same for at least 95 % | under 85 %, or no better than before |
| H5 | Another graphics path is close, not the same | `other path` is the same or close for at least 90 % | under 70 % |

Intervals: 95 %, bootstrap over patches. A patch counts as failed when a run ends in an error in one condition and not in another; it is dropped, and counted, when it fails in all.

### 3.1 Changed before the first row (2026-12-26)

No run of this study had been made when these were changed.

- **Other sets.** The 26 practice pieces are Infinite's own and hardly show the fault, while the pieces made by people do: in `docs/research/cheap-looking`, 16 of the 20 community pieces differed between two openings in one process, and 6 of the 26. Fixes drawn from the 26 alone would miss what matters. So 10 of the 20 community pieces, drawn by seed, join the practice set (36). Held out are now the other 10, 7 larger pieces by the owner that no study has opened (`art/`, `docs/showcase`) and 40 templates no study has used: 57. `data/corpus.json`. The bars did not change.
- **What was already seen of the held-out ones:** which outputs of the 10 community pieces differed between two openings, from the study above. Not why. No cause is looked for in them.
- **Time limit.** A run that takes over 5 minutes is stopped and counted as not measured; a piece whose reference is stopped is left out and counted. Without a graphics card six of the community pieces need 15 minutes to an hour a run.
- **`used`** plays the next *template* of the list first, not the next piece, so that a heavy neighbour does not use up the time.
- **Before** is the app of commit `fc2b0a21` plus the `everywhere` option of `proof.make`, which changes nothing when it is not asked for. It already leaves unseen frames undrawn.
- The hunt for causes uses `proof.make ... everywhere`, which measures every node and marks where in the chain a difference starts.

- **The reference is played first**, and a piece whose reference is stopped is not played again: it is left out whatever the other runs would say.
- **After** is the app of the commit that adds this line. The practice pieces are played on it before the held-out ones; if one still differs, its cause is repaired first and the app changes, never after the held-out rows exist.

Known before starting: on the calibration patches of proof-of-done `bci_alpha_bell` (sound) and `compositing` (picture) differed between two measurements in one process, and Shape Resonator did before its wait was added. So H1 may well fail.

### 3.2 Before the whole held-out run (2026-12-27)

The held-out run of 26 December was cut off after 2 rows. Those rows are thrown away (`data/held_out_before.jsonl` is written again from the start). No bar, set or condition changes.

- **Before** is the app of `fc2b0a21` as it stands, without the `everywhere` option named in 3.1: the patch that added only that option was never committed. `play.py` never asks for it, and 3.1 says it changes nothing when not asked for, so no measured number can differ.
- **Order:** calibration before, held-out before, held-out after, each once and whole. In the quiet conditions 3 runs at a time, beside at most one single-piece run of another study, so no more runs than the 4 cores.
- **Bars are read on:** H1 and H2 on held-out before, H4 and H5 on held-out after against before, H3 on calibration before.

## 4. Results

Not measured yet.

## 5. Held-out validation

Not measured yet.

## 6. Threats to validity (known in advance)

- One machine and software graphics. `other path` is a stand-in for another GPU and probably a kind one.
- Two seconds per piece. Slow drifts are missed.
- Only outputs are compared. A node that differs but reaches no output is not seen.
- Live inputs (camera, microphone, BCI hardware) are absent here.
- The 44 patches were used in proof-of-done, so the check was run on them before. Their results there are not used to choose fixes here.
