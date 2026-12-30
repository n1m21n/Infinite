# Sound to patch

Give the same sound twice, clean and through an effect, and get the effect back as Field Effect code.

**In the app:** File > Sound to Patch. Choose or drop the two files, press Match, compare A and B, Open as patch.

**From a terminal:** `infinite sound-to-patch <clean> <effected> [--agent claude|codex|antigravity|custom|none] [--out <folder>] [--rounds 1-3]`

**Without the app:** `tools/soundmatch` (`soundmatch selftest`, `demo <dir>`, `match <dry> <wet> --out <dir>`).

## How it works

Method after InvDSP (arXiv 2612.38842; repo `zmk5566/InvDSP`, MIT). The repo was read; the paper was not (arXiv was not
reachable when this was built). No code was copied and no model is trained.

| Step | What | Where |
|---|---|---|
| Probes | level per band, resonances, cutoffs, compression, harmonics, movement, echoes, decay, width | `src/core/soundmatch/Analysis.cpp` |
| Loss | two-size STFT + average spectrum + level movement; 0 = identical | same |
| Knob search | coordinate pattern search, then a sparse 1+1 evolution search, 180 tries | `Match.cpp` |
| Outer loop | the agent writes the kernel, up to 3 rounds, told what is still wrong and which knobs hit an end | `Match.cpp`, `AgentRoute.cpp` |
| No agent | fixed structures chosen from the probes: drive and filter, tremolo, chorus, compressor, echo, two-band EQ | `Match.cpp` |

The agent gets the measurements as text, never the audio. It runs on the user's own account or key.

Field gained one thing for this: `allpass(x, delaySamples, g, maxSamples)`. The fourth, literal argument reserves the line,
so the delay time can be a knob.

## Limits

- Needs both sounds, time-aligned. Only the first 12 seconds are used.
- Deep reverbs come out poorly.
- A Field Effect runs the same code on each channel, so stereo width cannot be reproduced.
- On Windows the prompt goes on the command line, where line breaks become spaces.
