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

## Compare and adjust (for agents)

Compares any two sounds, not only the same performance, and says what differs.

```
infinite compare <reference> <yours|patch.inf> [--keep <folder>] [--seconds n] [--rounds n] [--json]
```

Agents connected to a session (MCP or `api`) use `measure.compare node=<node> reference=<file> keep=<folder>`.

- `error`: the matcher's loss, 0 = identical.
- Differences, largest first: loudness, tone (by octave band), pitch (note by note for a melody), timing
  (start, notes, length), shape (attack, fall, uneven stretches), movement (level wobble), stereo width.
- With `keep`, each call is one round. The folder holds `reference.wav`, `first.wav`, `best.wav`, `best.inf`
  and `rounds.txt`. It says to stop when the error is under 0.5, at the round limit (8 unless said), or
  after three rounds with no real gain.

The agent makes the changes; `compare` only measures. Limits: the words describe level, spectrum, pitch and
timing, not timbre or space in general. Chords get no pitch. The first 12 s are compared.
