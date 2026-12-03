# Prior art: natural vocal pitch correction (C5)

Written 2026-12-03 for `docs/research/natural-pitch`. No source in this file was opened in full for this
study. **Known reference** means a standard paper the method follows, cited from its published
description; **Public controls** means what a product's manual and controls show. Every product here is
closed source, so its internals are inferred from its controls, never read.

## Products

| Product | Status | What it does | Gap this study targets |
|---|---|---|---|
| Antares Auto-Tune | Public controls | Live. Tracks F0 and glides it to the nearest scale note; Retune Speed sets the glide time (0 = the hard-tuned effect). Humanize slows correction on held notes, Flex-Tune corrects only notes already near the target, Natural Vibrato scales the vibrato. Formant and throat-length controls | One speed for both note centre and movement: fast flattens vibrato, slow leaves centres off |
| Celemony Melodyne | Public controls | Offline. Analyses a take into notes ("blobs"). Pitch Center moves each note's mean, Pitch Drift straightens the slow movement inside it, separately and by percentage. Formants kept by default | Needs analysis before playback; no live path |
| Logic Pro Flex Pitch, Cubase VariAudio | Public controls | Offline, in the DAW. Same split as Melodyne: per-note centre, drift and vibrato controls, formant shift | Same as Melodyne |
| Waves Tune Real-Time, iZotope Nectar pitch | Public controls | Live, Auto-Tune style note snapping with speed controls | Same trade-off as Auto-Tune |
| Infinite Key-Snap (`src/audio/dsp/KeySnapKernel.*`) | Read in repo | Snaps each spectral peak to the nearest semitone on its own | Moves partials apart (12-15 cents off harmonic in the baseline), no voicing gate, 46 ms latency |

## Methods

| Source | Status | Used for |
|---|---|---|
| A. de Cheveigné, H. Kawahara, "YIN, a fundamental frequency estimator for speech and music", JASA 111(4), 2002 | Known reference | The detector: cumulative mean normalised difference, absolute threshold, parabolic interpolation |
| M. Mauch, S. Dixon, "pYIN: a fundamental frequency estimator using probabilistic threshold distributions", ICASSP 2014 | Known reference | Ground-truth F0 (librosa's implementation), independent of the method's detector |
| E. Moulines, F. Charpentier, "Pitch-synchronous waveform processing techniques for text-to-speech synthesis using diphones", Speech Communication 9, 1990 | Known reference | TD-PSOLA: two-period windowed grains re-spaced at the new period, which keeps each period's spectral envelope |
| A. Röbel, X. Rodet, "Efficient spectral envelope estimation and its application to pitch shifting and envelope preservation", DAFx 2005 | Known reference | True envelope for the planned phase-vocoder shifter (section 12, not built) |
| J. Wilkins et al., "VocalSet: a singing voice dataset", ISMIR 2018 (CC BY 4.0, Zenodo) | Opened (dataset downloaded) | All test audio |

## Not found

No open, documented corrector that does Melodyne-style note-centre correction automatically and in real
time with a voicing gate. Absence in a search is not proof of absence.
