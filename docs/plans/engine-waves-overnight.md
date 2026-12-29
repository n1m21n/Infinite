# Engine waves after 13: working notes

Base: `origin/main` 596142005. One `feature/<wave>` branch per wave. Nothing goes into `main` without the owner's go-ahead.
Method: profile first, keep a change only when an A/B measurement shows a real gain and parity checks pass.

## Profile, round 1 (cloud Linux, 4 cores, llvmpipe; GPU times here are not representative)

| Area | Measured | Verdict |
|---|---|---|
| Load / save / undo, 600 nodes | 12 / 5 / 11 ms | Not worth changing |
| Graph edit, 600 nodes with 200 synths | about 8 ms (first build on open: about 400 ms) | Not worth changing. Corrects the earlier "85 to 390 ms per edit" reading: that was the first build |
| Canvas editor, 300 nodes | app code about 3% of samples, no hot spot | Dropped |
| Audio render of shipped patches | 20 s of audio in 1 to 2 s; slow patches are 88% software GL | Dropped |

## Next step

Find why `INFINITE_VIEW2DTEST` runs out of memory (it does so on unmodified builds too).
