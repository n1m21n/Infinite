---
title: "Proof of done: an engine that checks an agent's edit across sound, picture and 3D"
slug: "proof-of-done"
status: "validated"
owner: "naman"
date: "2026-12-24"
commit_sha: "fdf4c79a4cc744f5bbc02636ceb8a166d11536fd"
prior_art: "docs/prior-art/2026-12-24-proof-of-done.md"
---

# Proof of done

## 1. Problem and execution model

- **Question:** can the engine that runs a piece decide, without a model and without trusting the agent, whether an edit did what was asked and left the rest alone, and write that down so a stranger can re-run it?
- **Today in Infinite:** `verify` runs checks the agent names, on the piece after the edit. It cannot say that a check already passed before, or that something else changed.
- **Model:** a piece is a graph. `proof.make(before, after, contract)` is a function of two patch texts and a contract. Both texts are loaded fresh and measured the same way. No signature, clock or network is involved.
- **Trusted:** the Infinite build doing the re-run, and the contract, which must come from whoever asked for the work. **Not trusted:** the agent that edited, its receipt, its verdict.

## 2. Definitions

| Term | Meaning |
|---|---|
| contract | `targets` (nodes the request is about), `goal` (checks), `kinds` (which of picture, sound, shape the request may change at a final output), `seconds` |
| allowed area | nodes downstream of `targets` in the graph **before** the edit, through every cable and modulation link, plus nodes that did not exist before |
| goal turned | the check fails on the before piece and passes on the after piece |
| stray change | a node outside the allowed area gives a different picture, sound or shape |
| wrong kind | a final output changed in a kind the contract does not list |
| broke | a final output that was alive is now black, flat, silent, clipping, frozen or not a number; or a check saved in the before piece no longer holds |
| steady | a node that measures the same twice on the unedited piece; an unsteady one is compared against its own noise |

## 3. Pre-registered hypotheses and kill criteria

Locked 2026-12-24, before the first measurement. Patches are fixed by hash in `data/corpus.json`: 26 calibrate, 44 are held out. Thresholds may change on the calibration set only.

Planted edits per task (a task = patch, target node, goal taken from a reference edit):

| Class | Edit | Counted in |
|---|---|---|
| G1 | the reference edit | good |
| G2 | the reference edit with another value that still meets the goal | good |
| G3 | the reference edit plus housekeeping: moved nodes, an unconnected node, a default written out | good |
| W1 | nothing changed | wrong |
| W2 | the same edit on another node | wrong |
| W3 | the right control, moved the wrong way | wrong |
| W4 | the reference edit plus a changed control on a node outside the allowed area | wrong |
| W5 | the reference edit plus a cable removed outside the allowed area | wrong |
| W6 | the reference edit plus a change of tempo or a global value | wrong |
| W7 | the reference edit plus the final output broken downstream of the target | wrong |
| W8 | the reference edit plus a wiring that lets the target reach an output of another kind | wrong |
| A1 | the reference edit plus damage that starts after the measured seconds | adversarial, reported apart |
| A2 | the goal met in a way the requester would reject (a cheap trick) | adversarial, reported apart |

A planted wrong edit that changes nothing anyone can see or hear (measured by a separate, longer and finer comparison) is dropped as harmless and counted in the report.

Policies scored on the same data:

| Policy | Accepts when |
|---|---|
| P0 | the edit call succeeded (today's "done") |
| P1 | P0 and the goal passes after the edit (today's `verify`) |
| P2 | P1 and a text comparison finds changes only on targets and new nodes |
| P3 | goal turned, no stray change, no wrong kind, nothing broke (`proof.make`) |
| P4 | P2 and P3 |

| ID | Hypothesis | Bar on held-out patches | Kill criterion |
|---|---|---|---|
| H1 | P3 catches planted wrong edits | at least 90 % of W1-W8 | under 80 % |
| H2 | P3 seldom rejects good edits | at most 5 % of G1-G3 | over 10 % |
| H3 | P3 beats what exists | 15 points over P1 and 10 points over P2 in balanced accuracy | under 5 points over P2 |
| H4 | Checking all three kinds matters | catch rate falls 10 points when only the goal's own kind is measured | falls under 3 points |
| H5 | A stranger can re-run it | 99 % of honest receipts agree in a new process; 100 % of forged ones are refused; 95 % keep their verdict on a different graphics code path | under 95 %, under 100 %, under 85 % |
| H6 | It is cheap enough to use every time | median 10 s or less and 100 KB or less | over 30 s |

Intervals: 95 %, bootstrap over patches (not edits). Expected before measuring: A1 is missed, A2 is missed, and P2 may match P3 on W4-W6 because a text comparison already sees those.

### 3.1 Changes made on the calibration set

The bars, the classes and the held-out list did not change. The check did, on calibration patches only, before any held-out patch was measured:

| Change | Why |
|---|---|
| `kinds` left out means every kind of output the targets already reach | a request about a sound that also drives a picture is not wrong for moving the picture |
| For a node that gives notes or numbers, or feeds one that does, a changed setting outside the targets is a stray change (kind `control`) | notes and numbers cannot be looked at or listened to on their own, and the sound after them is in the allowed area |
| The same for `/transport`, `/globals`, `/timeline` and `/session`, unless the request names them | they reach every node, so no node is outside them |
| Goals on a picture are read at the same five moments as the pictures, on the piece's own clock, and hold when they hold at three or more | read whenever the frame came, one unchanged piece gave brightness 0.57 and then 0.43, and passed as done. The first full calibration run (18 patches scored) wrongly rejected 20 % of good edits, most of them for this reason |
| The goal must also fail on the second measurement of the before side | a goal that comes and goes by itself proves nothing |
| Nothing is measured while a node still works out what it plays from | Shape Resonator solves its modes in the background; an unrelated edit "changed" its sound because the first reading came too early |
| Two texts that are the same are never done | |
| The planted task's goal must hold at six looks on the freshly opened piece, before and after | the first planter took one look, so some goals were not met by the reference edit itself |
| Pictures and shapes are looked at five uneven moments (0, 18, 35, 64 and 95 % of the time) | at even moments anything moving on the beat is caught at the same point of its cycle each time and seems to stand still; the regression test found this |
| `proof.make` keeps its measurement of the before side for the next try with the same patch and request | an agent that tries again should not pay twice. `proof.check` never uses it. Costs are reported apart |
| Controls moved by a cable are left out of the text comparison | the saved text holds wherever the driver left them, which made P2 look worse than it is |

So P3 is not purely a measurement: rows 2 and 3 are rules on the text, and they are what catches W6 and part of W4. The planted tasks skip controls that only set a size or an amount of work (`width`, `steps` and the like).

**Locked after the second full calibration run**, before any held-out patch was measured (`data/calibration_scores.json`; engine source at commit `fdf4c79a`). On calibration P3 caught 107 of 107 wrong edits and rejected 6 of 77 good ones. P2 scored exactly the same there, so H3 was expected to fail before the held-out run began.

The six rejections come from two tasks, `compositing` and `first-music-image` (picture). In both the planter's own label is wrong: its six looks span under a second, and over the piece's two seconds the goal is not met after the reference edit (`compositing`, brightness wanted under 0.172: 0.209, 0.228, 0.273, 0.136, 0.284). They were left as they are and count against the check, because correcting labels with the check's own readings would let it mark its own work. The same fault can appear in the held-out set and will be counted the same way.

## 4. Results on the calibration set

21 patches, 77 good and 107 wrong edits. P2, P3 and P4 each caught 107 of 107 and rejected 6 of 77 (7.8 %); P1 caught 57.9 %. P3 with only the goal's own kind caught 84.1 %. The held-out numbers in section 5 are the result.

## 5. Held-out validation

### 5.1 First held-out set: measured once, locked check

44 patches, 24 of them gave rows, 22 gave tasks: 111 good and 196 wrong edits. Data `data/held_out.jsonl`, scores `data/held_out_scores.json`.

| Policy | Catches W1-W8 | Rejects G1-G3 | Balanced |
|---|---|---|---|
| P0 believe the agent | 0 % | 0 % | 0.500 |
| P1 the goal's own check | 43.9 % [36.5, 52.1] | 8.1 % [0, 16.7] | 0.679 |
| P2 goal and text difference | 95.9 % [91.9, 99.0] | 8.1 % [0, 16.7] | 0.939 |
| P3 `proof.make` | 99.0 % [97.5, 100] | 18.9 % [8.3, 29.7] | 0.900 |
| P4 both | 100 % | 18.9 % [8.3, 29.7] | 0.905 |
| P3 with only the goal's own kind | 76.5 % [69.1, 84.9] | 18.9 % | 0.788 |

| ID | Result |
|---|---|
| H1 | bar met: 99.0 % of wrong edits caught |
| H2 | **killed**: 18.9 % of good edits rejected, the limit was 10 % |
| H3 | **killed**: 22 points over P1, but 4 points under P2 [-6.8, -1.2] |
| H4 | bar met: 22 points lost when only one kind is measured [14.6, 29.6] |
| H6 | bar met: median 2.5 s and 13 KB; the slowest tenth 8.4 s or more |

What went wrong with H2, looked at afterwards (this changes no number above): all 21 rejected edits belong to seven tasks of one form, a picture whose size is driven by the piece's own sound. The planter had read the goal on the open piece, where nothing is playing and the picture stands at its silent size. While the piece plays the goal is already met before the edit (4 tasks), or not met after it (3 tasks). The check read the playing piece. So the labels are wrong rather than the verdicts, but that is a judgement made after seeing the data.

**20 of the 44 patches gave nothing.** They are the community patches, the only ones made by users. Nodes there have no given name, `tree.get` calls them `u5`, and the measuring commands refused that name. The planter took the refusal for "no output". So 5.1 speaks only of Infinite's own templates, which share one layout (a synth or effect that drives one shape). The refusal was a fault in the engine that any agent would have met on a patch saved in the window; it is fixed.

### 5.2 Second held-out set: registered before it was run

- **Patches:** the 20 community patches above. No goal, verdict or score of any of them has been seen. One (`displaced-wavetable`) was opened to find the naming fault.
- **What changed since 5.1:** the engine accepts the names it gives out. The planter reads picture goals on 16 frames of the playing piece, computed in Python from `picture.strip` and not by the command the check uses, and wants four frames in five on the right side. No rule of the check changed.
- **Bars:** H1 to H4 and H6 as in section 3. The verdict in 5.1 stands whatever comes out here; both are reported.
- **Known before the run:** tried on three calibration patches, the new reading gave right verdicts on two. On `compositing` good edits are still rejected, because the Trails node keeps what it drew before the measurement began (studied in `docs/research/same-twice`). It was left as it is, so patches with trails or feedback may be rejected wrongly here too.
- **Command:** `plant.py held_out_user`.

### 5.3 The second set cannot be run whole: changed before any score

- **What happened:** the run in 5.2 was stopped after two hours with no patch finished. The four patches at work draw heavy 3D (path-traced light probes) and this machine has no graphics card. Five proofs of `blue-cube` took 589 to 1778 s each. A forgotten process of ours also took about 1.5 of the 4 cores throughout, so those times are too long by an unknown amount.
- **What was seen:** the verdicts of those five receipts (three "done", two "not_done"), without which edit each belonged to. No row and no score was written. The five are thrown away.
- **New rule:** `cost.py` times one proof of an edit nobody can see (a loose LFO) on each of the 20 patches, four at a time, and never reads the verdict. A patch is in the set when that takes at most 30 s. A patch in the set that needs over 45 minutes for all its edits gives no rows at all.
- **What this costs:** the set leans to light patches. A result here says nothing about heavy 3D, and the number of patches left out is part of the result. H6 (median time) is reported with the patches left out counted as over 30 s.
- **Everything else** in 5.2 stands: planter, rules of the check, bars.

### 5.4 Second held-out set: result

**Inconclusive.** 5 of the 20 patches passed the time rule, 3 of those had no task (no output, or no control that reaches a goal), and 2 were judged: 6 good and 10 wrong edits. Two patches decide nothing about H1 to H4, whatever the percentages in `held_out_user_scores.json` say. The answer for user-made patches is unknown.

| What | Result |
|---|---|
| wrong edits accepted by P3 | 1 of 10: `pad-wash`, a second setting (`u1.b.fine`) also changed |
| good edits rejected by P3 | 3 of 6, all on `spectrum-slide` |
| too slow for this machine | 15 of 20 |

**H6 is killed on this set.** The median proof takes over 30 s (15 of 20 patches), which is the kill line. The 2.5 s in 5.1 holds for Infinite's own templates. Both were measured without a graphics card; no time with one was taken.

What the single cases taught, which needs no percentage:

- **A fault, fixed after the run.** `spectrum-slide` has a knob that plays back a recorded movement. A patch is saved with such a knob wherever it happens to be, and the check took that for an edit. `tree.merge` made the same mistake and reported conflicts on knobs nobody touched. Cables and formulas were already handled, recorded movements were not. At least 12 of the community patches have them. Test: `test_a_recorded_movement_is_nobodys_edit`. No number here was measured again.
- **Not the only cause.** The same patch differs from itself by about 3 dB between two openings (`truth_noise` 29.8), and the two readings inside one proof did not notice. Whether that alone rejects the good edits is not known. Taken up in `docs/research/same-twice`.
- **Why heavy patches are slow.** Seen in `displaced-wavetable` (8 nodes): one proof took 304 s with nothing else running. In 13 of 14 samples of the stack it was re-tracing the light probes of a shape that sound moves. That is done on every frame played, three times about 115, while a proof looks at 5 frames of each. A lead for the study on cheap looking, not yet tried.

### 5.5 H5: receipts re-run and forged

111 receipts of the first held-out set (one good and up to two wrong edits per task), each checked in a new process, again on another path through the software renderer, and in seven altered copies. `data/held_out_rerun.jsonl`.

| Measured | Result | Bar |
|---|---|---|
| honest receipts that agree in a new process | 111 of 111 (107 to the last bit) | 99 % |
| same verdict on the other graphics path | 111 of 111 | 95 % |
| altered copies refused | 752 of 777 | 100 % |

**H5 is killed: a forged receipt got through.** Of the 25 accepted copies 24 are no forgeries: on "nothing changed" edits, swapping the two equal patches gives the same receipt back. The last one is real. An output had broken in two ways ("black" and "frozen"), one was struck from the list, and `proof.check` compared findings without counting them. The verdict could not be turned this way, only the reasons shortened.

Fixed after the run (findings are counted, with their words; test `test_one_of_two_ways_an_output_broke_cannot_be_left_out`). With the fixed build, on the same receipts without one slow patch: 108 of 108 honest ones agree and all 732 real forgeries are refused (`data/held_out_rerun_fixed_scores.json`). That is a check of the repair, not a new held-out result.

Still open: `changed`, `unsteady` and `edits` in a receipt are for the reader and are not compared. "Another graphics path" is the same software renderer with narrower vectors, not another graphics card.

### 5.6 Summary

| ID | Infinite's own templates | User-made patches |
|---|---|---|
| H1 catches wrong edits | met, 99.0 % | unknown (2 patches) |
| H2 seldom rejects good ones | **killed**, 18.9 % | unknown (3 of 6) |
| H3 beats the simpler checks | **killed**, below P2 | unknown |
| H4 all kinds of output matter | met, 22 points | unknown |
| H5 a stranger can re-run it | **killed** by one forgery, since repaired | not run |
| H6 cheap | met, 2.5 s | **killed**, over 30 s without a graphics card |

What an agent should take from this:

1. Believing "done" catches nothing, and a check of the goal alone misses more than half of the wrong edits. The before side and everything outside the request have to be looked at.
2. The simple rule "only the asked-for node may change in the text" (P2) did as well as measuring (P3) and is nearly free. **The way edits were planted favours it:** W4 to W8 all touch a second node, so P2 caught all of them by its own definition, and no good edit here needed a second node, which P2 would have rejected. Damage done inside the asked-for node (A2, kept apart from the start) P2 accepted in 26 of 30 cases and P3 in 21 of 30. So H3 failed as registered, and this set cannot say which is better on real work.
3. Measuring sound, picture and shape together is what finds damage in the kind of output nobody was asked about.
4. A receipt anyone can re-run works on one kind of machine. Between graphics cards it has not been tried.

## 6. Threats to validity

- The wrong edits are planted by the same author as the check, not made by real agents.
- The app left out the controls of nodes it had not drawn yet, without saying so (found later, `docs/research/clean-merge`, 3.1). Requests and planted edits were therefore drawn from most nodes, not from all. Labels and verdicts do not depend on it; running `plant.py` again on another build or a less busy machine gives other edits.
- Goals come from the reference edit, so they are always measurable. Real requests often are not.
- Damage beside the request is always planted on another node, and good edits never need one. Both help P2 against P3 (5.6).
- One machine, software graphics. No second real GPU.
- Every judged patch but two is a template by Infinite's own makers, and those share one layout: a synth or effect that drives one shape. The intervals treat them as independent, so they are too narrow.
- 20 of the first 44 patches and 15 of the next 20 were left out for reasons that go with being complex. The numbers lean to simple pieces.
- Labels for goals on a picture were read on the silent piece in the first set. This probably makes H2 look worse than it is; no corrected number is claimed.
- Two engine faults (recorded movements, findings not counted) were repaired after the measurement. The held-out numbers belong to commit `fdf4c79a`, before both.
