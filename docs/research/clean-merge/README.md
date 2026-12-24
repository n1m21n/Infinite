---
title: "Clean joins that break: two edits of one live piece, each right alone"
slug: "clean-merge"
status: "pre-registered"
owner: "naman"
date: "2026-12-24"
prior_art: "docs/prior-art/2026-12-24-clean-merge.md"
---

# Clean joins that break

## 1. Problem and execution model

- **Question:** a person and an agent start from the same piece, each makes one change that does what was asked, and the two changes join without a conflict. How often is one of the two results gone in the joined piece, and what finds it?
- **Why it matters:** a shared editor that only asks "did both touch the same value" tells both sides they are fine.
- **Model:** `tree.merge(base, mine, theirs)` joins two versions control by control. `proof.make(base, joined, both requests)` then measures the joined piece against both goals. The person keeps working in their own copy meanwhile.

## 2. Definitions

| Term | Meaning |
|---|---|
| request | a node, one of its controls, and a goal (a check that fails on the base and passes after the change), found as in `docs/research/proof-of-done` |
| pair | two requests on one patch, drawn independently and without looking at how they interact; the same node may be drawn twice, the same control is a conflict |
| clean | `tree.merge` reports no conflict |
| lost | at least one of the two goals, met by its own change alone, is not met by the joined piece |

## 3. Pre-registered hypotheses and kill criteria

Locked 2026-12-24, before the first pair was measured. Patches: the split of `docs/research/proof-of-done/data/corpus.json` (26 to debug on, 44 held out), other random numbers. Up to 8 pairs a patch.

| Warning rule | Warns when |
|---|---|
| L0 | the join has a conflict (what a shared editor does today) |
| L1 | both changes are on one node (locking a node) |
| L2 | both changed nodes reach a common output (locking everything downstream) |
| L3 | the joined piece does not pass `proof.make` for both requests |

| ID | Hypothesis | Bar on held-out patches | Kill criterion |
|---|---|---|---|
| H1 | Clean joins lose a result often enough to matter | at least 5 % of clean pairs | under 1 % |
| H2 | L1 is not enough | L1 warns of under half of the lost pairs | warns of 90 % or more |
| H3 | L2 is safe but cries wolf | warns of 95 % of the lost pairs, and at least half of its warnings are false | under half of its warnings are false |
| H4 | L3 finds them | 95 % of the lost pairs, false alarms on at most 5 % of the others | under 80 %, or over 10 % |
| H5 | The loser can be repaired without asking anyone | trying 7 other values of the losing change on the joined piece meets both goals in at least half of the lost pairs | under a quarter |

Intervals: 95 %, bootstrap over patches. H4 is partly true by construction: the goals `proof.make` checks are the goals that define "lost", measured again by separate commands in a separate session. What it can still get wrong is noise and its other rules. Expected before measuring: most lost pairs are two changes to the loudness or brightness of one output.

### 3.1 Settled while writing the script

One calibration patch was run to try the script (3 pairs, none lost). No bar changed.

- Six requests are drawn per patch and up to 8 of their pairs are taken, so pairs of one patch share requests. That is why the intervals resample patches.
- The very same request drawn twice is dropped: two people who want the same change do not disagree.
- A pair whose joined piece meets a goal once and not the next time is dropped and counted.
- Goals on a picture are read on 16 frames of the playing piece and hold when four in five do, not on the open silent piece. That mistake spoiled labels in `docs/research/proof-of-done` (section 5.1) and was found before any pair here was measured.
- A patch that needs over 30 minutes gives no rows and is counted (this machine draws 3D without a graphics card).
- The engine joins with the fault of recorded movements fixed: before, a knob playing one back was reported as a conflict (`docs/research/proof-of-done`, section 5.4).
- Some pairs ask for the impossible: the same number of the same output over a line and under a lower one. No joined piece can meet both, so losing one says nothing about joining. Rates are given with and without them. H1 is judged without them and H5 with them, in both cases the harder way.
- **L4, added after the calibration run and before any held-out pair:** warns when the proof of the joined piece has a complaint that the proof of neither change alone has. L3 raised 7 false alarms in 40 there. Five are about moving pictures near the line: the proof takes 5 looks and asks for most of them, the label takes 16 frames and asks for four in five, so they can disagree with no join involved. The other two are an output that breaks only when both changes are in: the label "lost" does not know that harm, so it is counted apart. L4 has no bar and settles no hypothesis; H4 stays with L3 as registered.
- **The calibration set was measured twice.** The first run is kept in `data/calibration_first.jsonl` and is not used. On a busy machine the app left out the controls of nodes it had not drawn, without saying so, and the requests were drawn from the rest (hiding two nodes of `utility.inf` gives the first run's requests again, one for one). `get_params` now draws the node first. A session with no window also let undrawn frames pile up to 2.5 GB on a software renderer; it now keeps 16. Test for both: `tests/headless/session/test_session.py`, fails on the old build. No held-out patch was opened.
- When both goals are lost, the second request is the one that is retried.
- **Method locked** after the second calibration run (67 clean pairs from 13 of 26 patches, 23 lost, 16 of those impossible, no errors; `data/calibration_scores.json`). L3 raised 4 false alarms in 44 there, 9 %, over the 5 % bar of H4; it is not tuned. Everything after this line is measured on held-out patches with the scripts and the app as they are at the commit that adds this line.
- **The held-out run was cut once, after the lock.** A two-hour limit on background jobs stopped it with 17 of 44 patches finished and written. `pairs.py --resume` was added to keep those rows as they were and measure only the rest; patches in the middle were started again from their beginning, and nothing had been scored. The measuring and scoring code did not change.

## 4. Results

Not measured yet.

## 5. Held-out validation

Not measured yet.

## 6. Threats to validity (known in advance)

- Requests are drawn at random, not taken from people working together. The rate says how a piece behaves under two arbitrary requests, not how often a real team is hurt.
- Goals sit halfway between the value before and after the change. A looser goal is lost less often.
- One change a side. Real edits have many.
