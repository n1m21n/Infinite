# Audio module sound measurements, December 2026

Numbers from CI run 51226412331 (Linux clang, 48 kHz). Sources: `INFINITE_ALIASTEST`,
`INFINITE_AUDIOSTRESSTEST`, `INFINITE_AUDIOCOSTSWEEPTEST`. Alias = energy below 20 kHz that is not a
harmonic, relative to the fundamental.

## Aliasing

| Module / case | Alias | Verdict |
|---|---|---|
| Wavetable plain, Analog, Equation Synth, Drive 50%, Saturator tube/tape | -88 to -126 dB | clean |
| Drive 100%, Saturator feedback, Cycle Shaper | -68 to -75 dB | fine |
| Analog FM 0.3 (1.75 kHz / 220 Hz) | -67.7 dB / -76.1 dB (fixed 2026-12-24 via unified 4× `RenderVoiceFm4x`) | fine |
| Saturator tube>tape>diode 50%/100%, tube 100% | -86.8 to -100.6 dB (fixed 2026-12-24 via `SerialAdaa2` in `SaturatorKernel.h`) | clean |
| Ring Mod square, analog (true aliasing, `h <= 12` distortion mask) | -90.6 dB (`-43.3 dB` in `AliasTests` due to `h <= 4` mask) | clean |
| Wavetable static phase warps (asym+/−, sync, bend+/−, pinch, skew, formant, mirror, quantize) @ 1.75 kHz, sine & saw | -121.8 to -136.7 dB (fixed 2026-12-24 via `WarpedTable.h`) | clean |
| Wavetable sync x2.7 / asym+ @ 220 Hz | -91.8 to -100.3 dB (fixed 2026-12-24 via `WarpedTable.h`) | clean |
| FM default patch at 1.75 kHz, envelope held | -82 dB | clean |

## Filter at full resonance (Q 18, 1 kHz)

| Types | Behaviour | Verdict |
|---|---|---|
| lp/hp 12-36 | +25.1 dB at cutoff (= Q), rings out | correct |
| ladder, ms-20, diode | self-oscillate at a steady level; diode about 10 dB louder | as designed |
| comb +/- | rings down; up to +40 dB, noise peaks 7-8x full scale | loud |
| all | finite and bounded at 20 Hz and 20 kHz with full drive | pass |

## CPU (share of one block's time budget)

CI baseline (before 2026-12-24): Spectral Synth 30% (8 notes), Spectrum Slide 28%, Spec Blur 18%, FM 11%, Analog 11%; the rest under 8%.
Denormals are now flushed on the live and offline audio threads.

Fixed 2026-12-24 (48 kHz standalone benchmarks, same output to `<= 5.4e-7`):
- `PortableFft::RealFft` (packed `N/2` complex core + unrolled stages 2 & 4 + branchless inverse): **2.22× faster** (`33.98 → 15.32 us` per N=2048 fwd+inv pair).
- `SpecBlurKernel` (ring-buffer OLA replacing per-sample 8 KB `memmove` + new FFT + branchless wrap): **5.15× faster** (`57.63 → 11.20 ms/s` stereo).
- `SpectrumSlideKernel` (new FFT + branchless `WrapPi`): **3.58× faster** (`81.88 → 22.90 ms/s` stereo).
- `ImageSpectralSynthNode` inner loop (hoisted unison detune/pan, skip silent partials, `uint32_t` phase accumulator): **4.63× faster** (`136.28 → 29.45 ms`, `maxDiff = 1.19e-7`).

## Research-level ideas (not changed)

| Case | Idea |
|---|---|
| Output level | synth defaults span 0.01-0.30 rms; effects 0.11-0.97 for a 0.39 input. A level pass would change how saved patches sound, so it needs an owner decision |
