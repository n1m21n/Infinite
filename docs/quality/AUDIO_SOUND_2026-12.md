# Audio module sound measurements, December 2026

Numbers from CI run 51226412331 (Linux clang, 48 kHz). Sources: `INFINITE_ALIASTEST`,
`INFINITE_AUDIOSTRESSTEST`, `INFINITE_AUDIOCOSTSWEEPTEST`. Alias = energy below 20 kHz that is not a
harmonic, relative to the fundamental.

## Aliasing

| Module / case | Alias | Verdict |
|---|---|---|
| Wavetable plain, Analog, Equation Synth, Drive 50%, Saturator tube/tape | -88 to -126 dB | clean |
| Drive 100%, Saturator feedback, Cycle Shaper | -68 to -75 dB | fine |
| Analog FM 0.3, Wavetable pinch, Saturator tube>tape>diode, Ring Mod analog | -43 to -53 dB | audible on high notes |
| Wavetable sync, bend+ (saw) at 1.75 kHz | -41 to -46 dB | audible on high notes |
| Wavetable asym+ 100% at 1.75 kHz | -15 to -16 dB | weakest case |
| FM default patch at 1.75 kHz | -34.5 dB | measured with a decaying envelope, so overstated; re-measuring held |

## Filter at full resonance (Q 18, 1 kHz)

| Types | Behaviour | Verdict |
|---|---|---|
| lp/hp 12-36 | +25.1 dB at cutoff (= Q), rings out | correct |
| ladder, ms-20, diode | self-oscillate at a steady level; diode about 10 dB louder | as designed |
| comb +/- | rings down; up to +40 dB, noise peaks 7-8x full scale | loud |
| all | finite and bounded at 20 Hz and 20 kHz with full drive | pass |

## CPU (share of one block's time budget)

Spectral Synth 30% (8 notes), Spectrum Slide 28%, Spec Blur 18%, FM 11%, Analog 11%; the rest under 8%.
Denormals are now flushed on the live and offline audio threads.

## Research-level ideas (not changed)

| Case | Idea |
|---|---|
| Wavetable asym+, bend+, sync, pinch | band-limit after the phase warp (oversample the voice, or anti-derivative anti-aliasing) |
| Spectral Synth, Spectrum Slide cost | profile the FFT stage |
| Output level | synth defaults span 0.01-0.30 rms; effects 0.11-0.97 for a 0.39 input. A level pass would change how saved patches sound, so it needs an owner decision |
