---
title: Polyphonic peak-locked pitch quantisation in a phase vocoder
seo_title: Polyphonic Pitch Quantisation DSP | Infinite
description: How Infinite's Key-Snap node quantises polyphonic audio to a musical scale in real time using peak-locked STFT phase-vocoder regions and stereo-linked phase rotation.
date: 2026-12-16
category: product
tags: [dsp, phase vocoder, pitch correction, audio effects, stft]
keywords: polyphonic pitch quantisation, phase vocoder pitch correction, peak locked phase vocoder, real time scale quantiser dsp, key snap infinite
image: assets/blog_polyphonic-peak-locked-pitch-quantisation-phase-vocoder-dsp.png
image_alt: Diagram of Infinite's Key-Snap STFT phase vocoder showing mid-spectrum peak detection, valley-to-valley region segmentation, 12-bit scale mask snapping, and identity phase-locked rotation
status: published
---

Most real-time pitch correction tools assume a single voice. They run a time-domain pitch detector such as YIN or autocorrelation, estimate one fundamental frequency `f0`, and resample the entire frame by a single ratio. That works on a dry vocal take, and breaks completely on a polyphonic chord, a layered synth pad, or an acoustic recording with background resonance. Recent open-source audio discussions on GitHub around modular synthesis blocks and signal-graph effect chains highlight the same architectural demand: real-time spectral processors that operate cleanly on arbitrary polyphonic audio without per-frame heap allocations or stereo phase drift.

In [Infinite](https://infinitedevices.org/), the **Key-Snap** node (`KeySnapKernel` in the `AudioEffects` palette) solves polyphonic pitch quantisation directly in the frequency domain. Instead of tracking one global `f0`, it runs a streaming STFT phase vocoder, detects up to `192` spectral peaks per frame, snaps each peak independently to the nearest pitch class in a chosen scale, and carries its neighbouring bins along using Laroche and Dolson's identity phase-locking scheme.

![Diagram of Infinite's Key-Snap STFT phase vocoder showing mid-spectrum peak detection, valley-to-valley region segmentation, 12-bit scale mask snapping, and identity phase-locked rotation](https://infinitedevices.org/assets/blog_polyphonic-peak-locked-pitch-quantisation-phase-vocoder-dsp.png)

## Why monophonic pitch detectors fail on chords

When two notes sound together, their waveforms interfere in the time domain. An autocorrelation detector locks onto whichever sub-harmonic or difference tone dominates the window, and shifting the whole frame moves both notes by the same interval. Even if the root note lands in key, the fifth or third is pulled out of tune.

Operating bin-by-bin in the short-time Fourier transform avoids that bottleneck. Each harmonic or partial occupies its own spectral peak. If a C major triad contains an out-of-tune E partial and an in-tune G partial, a spectral quantiser can shift only the E peak and its local skirt while leaving G untouched. Because **Key-Snap** processes spectral peaks rather than monophonic `f0` estimates, it is polyphonic by construction: chords, **Partials** textures, drum resonances, and layered **Analog** patches are all handled by the same kernel.

## Sample-rate invariant STFT framing

A common bug in fixed-size FFT effects is letting the window size `N` stay constant across sample rates. A `2048`-sample FFT at `48 kHz` spans `42.7 ms` with `23.4 Hz` bin spacing; at `96 kHz`, the same `2048`-sample FFT halves the time window to `21.3 ms` and doubles bin spacing to `46.9 Hz`, causing low-frequency partials to merge across bins.

In `KeySnapKernel::PrepareToPlay`, the FFT order scales with the host sample rate so frame duration and Hz-per-bin resolution remain consistent:

```cpp
const int rateFactor = sampleRate > 132000.0 ? 4 : sampleRate > 66000.0 ? 2 : 1;
mLog2Fft = kBaseLog2Fft + (rateFactor == 4 ? 2 : rateFactor == 2 ? 1 : 0);
mFftSize = 1 << mLog2Fft;
mHopSize = mFftSize / 4;
```

This keeps `mFftSize` at `2048` samples for `44.1` and `48 kHz`, `4096` for `88.2` and `96 kHz`, and `8192` above `132 kHz`, with `75%` overlap (`hop = N / 4`), a periodic Hann window, and overlap-add normalisation of `1.0 / (mFftSize * 1.5)`. The resulting framing latency (`mFftSize` samples) is reported to the [lock-free audio graph](https://infinitedevices.org/blog/lock-free-audio-graph-pdc-and-parameter-mailboxes.html) so plugin delay compensation aligns parallel chains automatically.

## Peak detection and valley-to-valley regions

For each hop, `KeySnapKernel::ProcessFrame` computes magnitude, wrapped phase, and instantaneous bin frequency from the phase difference across consecutive hops:

```cpp
const float dev = WrapPi(phase - st.phasePrev[k] - (float)k * hopPhaseAdv);
mInstBin[k] = (float)k + dev / hopPhaseAdv;
```

A bin `k` is marked as a spectral peak (`kMaxPeaks = 192`) when it dominates a 5-bin neighbourhood (`m > mMag[k - 1] && m >= mMag[k + 1] && m > mMag[k - 2] && m >= mMag[k + 2]`) and exceeds both a relative floor (`0.01f`, or `-40 dB` below the frame's strongest bin) and an absolute floor (`1e-3f`). Quieter noise-floor bins pass through without forced quantisation.

To avoid tearing the sidebands of a windowed sinusoid apart, each peak claims a contiguous region `[lo, hi]` extending down to the local magnitude valley below it and up to the local valley above it. Moving the entire valley-to-valley region by an integer bin shift `shift = pTarget - p` preserves the shape of each spectral lobe.

## Scale masks, glide tracking, and identity phase locking

For each peak whose instantaneous frequency falls between `40 Hz` and `8000 Hz`, **Key-Snap** converts frequency to continuous MIDI note space and searches a `±6` semitone window against a 12-bit pitch-class `ScaleMask`. The `snap` parameter (`0.0` to `1.0`) scales the target semitone correction, while `glide` (`0` to `500 ms`, default `60 ms`) smooths transitions with a per-hop exponential filter (`1 - exp(-hop / (sr * glideSec))`) that searches `±1` bin in the previous frame's `hasSynth` map to track moving partials.

Simply shifting bins without phase adjustment causes metallic phasiness when overlap-added. Following Laroche and Dolson (1999), `KeySnapKernel` advances the synthesis phase at `pTarget` by `hopPhaseAdv * inst * ratio`, computes a single rotation angle `theta = newPhase - mPhaseA[p]`, and rotates every bin in `[lo, hi]` by `(cos(theta), sin(theta))` rigidly:

```cpp
const float theta = newPhase - mPhaseA[p];
const float rc = cosf(theta);
const float rs = sinf(theta);
for (int k = lo; k <= hi; k++) {
   const int kt = k + shift;
   if (kt < 1 || kt >= mNumBins) continue;
   mMapTarget[k] = kt;
   mMapRc[k] = rc;
   mMapRs[k] = rs;
}
```

Identity phase locking keeps the relative phase relationships across a peak's main lobe intact, eliminating the hollow smear of classic phase vocoders. For a closer look at how Infinite pairs phase-vocoder engines with time-domain WSOLA, see the [dual-engine pitch shifting](https://infinitedevices.org/blog/dual-engine-pitch-shifting-wsola-vs-phase-vocoder-dsp.html) breakdown.

## Stereo-linked mid-spectrum mapping

Running independent peak detection on left and right channels introduces subtle bin-assignment differences whenever a stereo source pans or has decorrelated reverb tails, collapsing the stereo image. **Key-Snap** avoids this by averaging all input channels into a mid spectrum (`mRe`, `mIm`), running `ProcessFrame(mMid)` once per hop to build `mMapTarget`, `mMapRc`, and `mMapRs`, and then calling `ApplyMapping` identically on every channel's own spectrum. Left and right channels experience the exact same bin shifts and phase rotations.

## Honest limits and where to try it

**Key-Snap** is designed for harmonic alignment and creative tuning rather than transparent formant-preserving vocal repitching: because each peak's valley-to-valley region shifts rigidly, large corrections above 3 to 4 semitones on solo vocals will shift vocal formants noticeably. It also introduces `2048` samples of framing latency (`42.7 ms` at `48 kHz`), which is compensated automatically by Infinite's PDC but makes live monitoring through the node feel slightly delayed compared to zero-latency time-domain effects.

You can patch **Key-Snap** after **Partials**, **Analog**, or an external **Audio In** by [downloading Infinite](https://infinitedevices.org/download.html) or exploring ready-made harmonic and generative patches in the [Infinite preset library](https://infinitedevices.org/library.html).
