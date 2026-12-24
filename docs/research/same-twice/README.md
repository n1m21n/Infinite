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

Locked 2026-12-24, before any run of this study. Patches: the split of `docs/research/proof-of-done/data/corpus.json` (26 to debug on, 44 held out). Engine changes come from the 26 only. The 44 are measured on the engine as it is before those changes and after them.

| ID | Hypothesis | Bar on held-out patches | Kill criterion |
|---|---|---|---|
| H1 | The documented promise holds for the usual test | `again` is the same for at least 95 % | under 90 % |
| H2 | The usual test misses real differences | at least 10 % of the patches that pass `again` are not the same when `used` or `busy` | under 2 % |
| H3 | A few causes explain it | on the 26, at most 5 causes in the engine cover 80 % of the patches that differ | more than 10 |
| H4 | Fixing those causes carries over | after the fixes `again`, `used` and `busy` are all the same for at least 95 % | under 85 %, or no better than before |
| H5 | Another graphics path is close, not the same | `other path` is the same or close for at least 90 % | under 70 % |

Intervals: 95 %, bootstrap over patches. A patch counts as failed when a run ends in an error in one condition and not in another; it is dropped, and counted, when it fails in all.

Known before starting: on the calibration patches of proof-of-done `bci_alpha_bell` (sound) and `compositing` (picture) differed between two measurements in one process, and Shape Resonator did before its wait was added. So H1 may well fail.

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
