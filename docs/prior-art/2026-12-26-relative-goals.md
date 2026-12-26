# Prior art: goals that compare with the state before the edit

Searched 2026-12-26: web search and arXiv index, this repo. `OPENED (part)` = the paper was fetched and its abstract and first pages read, by summary. `Seen in search only (do not cite as verified)` = title only. Absence in a search is not proof of absence.

| Source | Status | What it shows | What it leaves open |
|---|---|---|---|
| Dutta et al., "Detecting Flaky Tests in Probabilistic and Machine Learning Applications" (FLASH), ISSTA 2020 | OPENED (part) | 45 of 75 studied flaky-test fixes come from random behaviour; the most common fix is to move the threshold of an assertion (15 of 79). Reruns with other seeds find assertions that sit too near the line | Lines are kept, only better placed. No before and after |
| "Bidirectional Empowerment of Metamorphic Testing and Large Language Models", arXiv 2605.13898 | OPENED (part) | Metamorphic testing: check a relation between two related runs instead of one run against a known answer | Software tests. The relation comes from the tester, not from what a person asked for |
| PaintBench, arXiv 2606.00188 | OPENED (part) | Edits to a picture scored by pixels, against the input and one right answer, no judge model | Needs the one right answer; still pictures |
| VeriEdit-Bench, arXiv 2610.04381 | see `2026-12-24-proof-of-done.md` | "Change this, keep the rest" as numbers | A benchmark with known answers |
| StraySpark, LivePilot | see `2026-12-24-proof-of-done.md` | Read a value before and after | One moment, no movement, no noise |

## New here, stated narrowly

Not new: comparing before with after; comparing two runs on the same clock (common random numbers in simulation).
Not found: how often an agent's "done" goes wrong because the request was turned into a fixed number read on a piece at rest, on pieces that move; and whether stating the same request as "more than before, at the same moments" mends it without letting wrong edits through.
