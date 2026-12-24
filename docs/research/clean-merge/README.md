---
title: "Clean joins that break: two edits of one live piece, each right alone"
slug: "clean-merge"
status: "validated"
owner: "naman"
date: "2026-12-24"
commit_sha: "b1111dcf3102c0c8983de1776ffa37dbe23f7f24"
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

**In short:** two changes that are each right alone, joined without any conflict, can spoil each other in a real and repeatable way (7 practice pairs, every one the same in 6 openings of 6). How often that happens was **not** established: on held-out patches no such loss survived a repeat check. The check meant to catch it raises too many false alarms, and trying other values does not repair it. What is useful now: ask first whether the two requests can both be met at all.

Practice set, 67 clean pairs from 13 of 26 patches: 23 lost, 16 of them impossible requests. Of the 51 possible pairs 7 were lost. Example: `notes.inf`, two detune knobs of one synth, each lowers the loudness under the line alone, both together do not.

## 5. Held-out validation

63 clean pairs from 17 of 44 patches, all about sound. No pairs from 16 patches over 30 minutes, 9 with fewer than two requests, 2 with no output. No errors, no conflicts.

| ID | Measured (95 %) | By the registered bar | What it is worth |
|---|---|---|---|
| H1 | 5 of 42 possible pairs lost, 11.9 % (0 to 31) | number over the bar | **Not supported.** All 5 are from one patch that is not the same twice, and none holds up (5.1). The other 34 possible pairs lost nothing |
| H2 | L1 warns of 10 of 26 lost pairs, 38 % (8 to 75) | met | Weak: the interval crosses the bar, and all 10 are impossible requests |
| H3 | L2 warns of 26 of 26; 59 % of its warnings are false (44 to 77) | met | Empty: L2 warned of every pair in both sets, so it says nothing |
| H4 | L3 finds 25 of 26, 96 %; false alarms 5 of 37, 13.5 % (0 to 35) | **killed**, over 10 % | 21 of the 25 are impossible requests |
| H5 | 1 of 26 repaired, 3.8 % (0 to 11) | **killed** | Nothing can repair the 21 impossible ones; of the other 5, 1, and that loss was not real. Practice: 3 of the 7 real losses |

L4 (no bar): finds 22 of 26, false alarms 1 of 37.

### 5.1 Are the losses real? (added after the score, not registered)

`spectrum-slide.inf` was known to differ from itself by about 3 dB between openings. So every lost pair that could have been met was opened 6 more times, reading each change alone and the join. Rule, written before running it: real when each change meets its goal alone in at least 5 of 6 and the join misses one in at least 5 of 6.

| Set | Lost, possible | Real | What was seen |
|---|---|---|---|
| practice | 7 | 7 | each change alone 6 of 6; the lost goal in the join 0 of 6, every time |
| held-out | 5 | 0 | in each pair at least one change alone meets its goal in only 2 or 3 of 6 |

In four of the held-out pairs the join misses the goal 6 times of 6, so joining may make it worse there. That cannot be told from a goal that is a coin toss to begin with.

### 5.2 Why the check cries wolf

All 5 false alarms are from two patches (`pad-wash.inf`, `spectrum-slide.inf`), and in all 5 the proof of a lone change already complained. The join is not at fault: the goal lies inside the piece's own noise, and proof and label read it at different moments. L4 removes 4 of the 5 but misses more losses.

### 5.3 What follows

1. **Same piece, same twice** comes first (`docs/research/same-twice`). One piece that wobbles made up all of the headline number here.
2. A shared editor should compare the two *requests* before joining: 21 of 26 losses are "louder than X" against "quieter than Y" on one output, visible without rendering anything. `score.py` does it in five lines (`impossible`); it is not in the app.
3. A goal should be refused when it lies inside the piece's own noise. `proof.make` does not do that for goals yet.

## 6. Threats to validity (known in advance)

- Requests are drawn at random, not taken from people working together. The rate says how a piece behaves under two arbitrary requests, not how often a real team is hurt.
- Goals sit halfway between the value before and after the change. A looser goal is lost less often.
- One change a side. Real edits have many.
- **Held-out pairs are only about sound**, 14 of the 17 patches are Infinite's own templates and 3 are community pieces. Nothing is known here about pictures or 3D.
- 16 of 44 held-out patches were too slow for this machine. They are the large and the visual ones, so the sample leans to small pieces.
- Practice losses are real but were seen on the set the method was tuned on. They show that the effect exists, not how common it is.
- The repeat check looked at lost pairs only. A pair counted as fine by luck would not be found.
