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
- When both goals are lost, the second request is the one that is retried.

## 4. Results

Not measured yet.

## 5. Held-out validation

Not measured yet.

## 6. Threats to validity (known in advance)

- Requests are drawn at random, not taken from people working together. The rate says how a piece behaves under two arbitrary requests, not how often a real team is hurt.
- Goals sit halfway between the value before and after the change. A looser goal is lost less often.
- One change a side. Real edits have many.
