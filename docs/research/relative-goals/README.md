---
title: "Brighter than what? Requests checked against the piece before the edit"
slug: "relative-goals"
status: "pre-registered"
owner: "naman"
date: "2026-12-26"
prior_art: "docs/prior-art/2026-12-26-relative-goals.md"
---

# Brighter than what?

## 1. Problem and execution model

- **Question:** an agent is asked to make something brighter. Should "done" mean *brighter than a number* or *brighter than it was, at the same moments*?
- **Why it matters:** `proof.make` rejected 18.9 % of good edits (`docs/research/proof-of-done`, H2, killed at 10 %). All 21 rejected edits were pictures driven by the piece's own sound. The line had been read on the piece at rest, and the check reads it while it plays. An agent that is told "not done" about good work does it again, or stops trusting the check. In the same study only 2 of 20 pieces made by people could be judged.
- **Model:** as in `proof-of-done`. Both versions are played from their start on the piece's own clock and looked at in the same five moments, so before and after can be compared moment by moment.
- **What is built:** a goal may say `"is": "more"` or `"less"` instead of `over` or `under` with a value. It holds when, over the five moments, the number moved the asked way on balance and by more than a small step and more than the piece's own noise. A goal with a line that the piece crosses by itself is told apart from one that was missed.

## 2. Definitions

| Term | Meaning |
|---|---|
| request | a node, one of its controls and a direction (brighter, darker, more contrast, less, louder, quieter, sharper, duller), found as in `proof-of-done`: by turning the control on the open piece, at rest |
| line | the request as a fixed number, halfway between before and after as read at rest. What the first study did |
| relative | the same request as `more` or `less` than before |
| good, wrong | the planted classes G1 to G3 and W1 to W8 of `proof-of-done`, same planter, other random numbers |
| went the asked way | a separate reading of the playing piece (16 frames of `picture.strip`, or `measure.audio` over two seconds) moved in the asked direction |
| judged piece | a piece that gives at least one request with its good and wrong edits within 45 minutes on this machine |

## 3. Pre-registered hypotheses and kill criteria

Locked 2026-12-26, before the engine was changed and before any run of this study.

Every edit is proved once, with both wordings in one contract, and the verdict for each wording is read from the findings that are not about the other.

| Set | Pieces | Use |
|---|---|---|
| practice | the 26 calibration pieces of `proof-of-done` and the 24 templates of its first held-out set, which are spent | tuning |
| T | 100 templates drawn by seed from the 398 never used in any study here | held out |
| U | pieces made by people: the 20 community pieces, 6 from `art/` and 1 from `docs/showcase` | held out |

| ID | Hypothesis | Bar | Kill criterion |
|---|---|---|---|
| H1 | Relative goals seldom reject good edits | on T, at most 5 % of G1 to G3 | over 10 % |
| H2 | They still catch wrong ones | on T, at least 95 % of W1 to W8 | under 90 % |
| H3 | It is the wording that does it | on T, relative rejects at least 5 points fewer good edits than the line | under 2 points |
| H4 | Pieces made by people can be judged | at least 12 of the 27 in U are judged | under 8 |
| H5 | H1 and H2 hold for them too | on U, the bars of H1 and H2; decided only when at least 8 pieces are judged | the kill lines of H1 and H2 |

- A good edit that did **not** go the asked way by the separate reading is no good edit: the control did something else once the piece played. It is left out for both wordings and counted.
- Wrong edits that change nothing by the separate comparison of `proof-of-done` are dropped as harmless and counted, as there.
- Intervals: 95 %, bootstrap over pieces.
- P2 of `proof-of-done` (only the asked-for node may differ in the text) is not compared again: the way edits are planted favours it, and that is not repaired here.

Known before starting: results of two pieces in U (`spectrum-slide`, `pad-wash`) and of five proofs of a third (`blue-cube`) were seen in the first study. `spectrum-slide` is known not to be the same twice. No rule is tuned on U.

### 3.1 Settled on the practice pieces

- **The rule.** Over the five moments, the mean of (after minus before) must exceed the least step in the asked direction, and more moments must move that way than the other. The least step is `by` when the goal gives one, else 1 dB for a level (about what an ear can tell), else 2 % of the number itself and at least 0.002 for a picture. Three times the difference between two plays of the untouched piece is asked for when that is more.
- **1 dB, not 0.5.** The first practice run (12 pieces, stopped) used 0.5 dB and accepted a wrong edit that made the piece 0.6 dB quieter by accident. The planter's own bar for "went the asked way" was moved with it.
- **A price known in advance:** a request that says only "quieter" is met by anything downstream of the asked-for node that makes the output quieter. The line, which sits halfway to the reference edit, refuses small accidents of that kind.
- **Names.** 14 of the 27 community pieces, 10 of the 20 in U, were saved before nodes had lasting names. Opened twice, every node of such a piece had another name, so `proof.make` given the *file* called every node gone and rejected everything. The studies before this one were not hit: they first let the app write the text again. Repaired: a node without a name takes its number in the file.
- **What a transparent picture looks like is not settled in the app.** The proof counts transparent as black, as the output window does; `picture.strip` and exported movies show the colour underneath. A change of a background's opacity can therefore be plain in one and invisible in the other. Left as it is and counted as it falls.
- **Method locked 2026-12-26** after 50 practice pieces (42 judged): no change to the rule, the planter or the bars from here on. T and U run on the app of the commit that adds this line. The practice app was three repairs older; none touches the rule. T runs one piece at a time beside another study, U three at a time. That moves only how much fits into 45 minutes.

### 3.2 Added before T and U were run (2026-12-27)

No row of T or U existed. The rule, the planter, the sets and the bars are unchanged.

- **Reported beside H1 to H5 and deciding nothing** (`scripts/baselines.py`, from the same rows): "believe the agent"; "the line passes after the edit", which is what `verify` does today; and an exact two-sided sign test over pieces of whether the line refuses more good edits than the relative wording. On the practice rows: the line after the edit catches 191 of 347 wrong edits and refuses 7 of 193 good ones; 8 pieces favour the relative wording, none the line, p = 0.008.
- **Machine:** the cloud container of this date (4 threads, 15 GB, no graphics card). T runs one piece at a time beside at most one other study, U three at a time with nothing else heavy.
- **Once.** A set is run once. A run cut off by the machine is thrown away whole, said here, and run again; rows are never mixed.

### 3.3 A cut-off run of U (2026-12-29)

The first run of U, started 27 December 09:46 UTC, stopped when the machine was restarted, with 22 of 27 pieces written. As 3.2 says, it is thrown away whole and U is run again. Of it only the number of rows and seconds of each piece had been looked at, no verdict. Nothing is changed.

The next start, 29 December, was stopped after a minute: the app died on most pieces with an illegal instruction. The software renderer's shader cache, made before the restart, held code the restarted machine could not run. With the cache cleared the same pieces open. Those rows are thrown away too; no piece had been judged in them.

### 3.4 On hold (2026-12-29)

The owner asked for other research areas, and the study is on hold. The run of U started on 29 December after 3.3 was stopped part way; its rows are not used and no verdict in them was looked at. No result for T or U exists.

## 4. Results

Practice only, so no evidence yet: of 193 good edits the line refuses 11.4 % (4.7 to 18.5) and the relative request none. Of 347 wrong ones the line catches 98.6 %, the relative request 98.0 %. The 7 it accepts are 4 of W4, all of them the transparent backgrounds of 3.1, and 3 of W2.

## 5. Held-out validation

Not measured yet.

## 6. Threats to validity (known in advance)

- The planter is the same as in the first study and so are its blind spots: damage beside the request is always on another node.
- H1 and "went the asked way" both compare before with after, so they can agree by construction. They use other moments, other code and other numbers of frames.
- Requests are made up from controls and directions, not collected from people.
- One machine, software graphics.
- T shares one layout: a synth or an effect that drives one shape.
