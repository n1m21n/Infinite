# Cymbal (cymbals and gongs)

A round, domed metal plate with a free rim that bends nonlinearly. A note strikes it and sets its
size: the lowest mode is the note's pitch. Soft hits ring; hard hits glide in pitch and push energy
up into a crash. One plate per node: hits pile up on what is still ringing.

Knobs: position (centre to rim), hardness, crash (how far a full-velocity hit bends it), tune,
decay, damp, dome (how high the plate is curved, in 21 steps), volume. Changing the dome stops
what is ringing. Factory presets: Crash Cymbal, Ride Cymbal, Gong, Small Gong, Choked Splash.

## The solver (`src/audio/dsp/DomeKernel.h`)

Marguerre's shallow-shell form of the von Karman equations on the unit disc, with a dome
`mu (1 - r^2)` in thicknesses and a free rim. The shell's modes are built from the free plate's
Bessel modes and the stress field from the clamped plate's; 80 modes, four stress shapes per
angular order. The cosine and sine twins of each shape share their coupling numbers, which is what
makes it cheap enough. The dome's linear stiffness is in the mode frequencies and is stepped
exactly; the rest is stepped explicitly, every sample (a force held over two samples blows up). The
output passes a two-pole high-pass at 1.3 times the lowest mode.

These are the standard textbook equations. The shell papers could not be opened while building, so
the code was not compared with a published implementation. What was checked: a flat plate matches
the tabulated free-plate frequencies (within 0.1 %), and with no loss the energy holds within 1.3 %.

## Limits

- The explicit step is only stable up to a hit strength that falls steeply with pitch (about
  `11 * (rate / (pitch * 480))^2.5`), so the strike is capped: high notes crash much less than low
  ones. The lowest mode stops at 600 Hz. An energy guard takes back energy the step should not
  have gained.
- Modes stop at a fifth of the sample rate (9.6 kHz at 48 kHz), so the top shimmer of a real
  cymbal is missing.
- Full velocity with the hardest stick at the rim can reach the output's soft ceiling, which rounds
  it off by a few dB.
- Retuning or bending a ringing plate far upward is not covered by the stability sweep.
- A real gong is not a shallow dome with a free rim (it has a turned rim and often a boss).

## Checks and cost

`cmake -S tools/plate -B build-plate && cmake --build build-plate && build-plate/plate check`
(plate frequencies, lossless energy, no blow-up across pitch, rate and strength); `plate bench` for
CPU cost, which `.github/workflows/plate.yml` runs on macOS, Linux and Windows. It costs nothing
once it has rung down. The node's own checks are in `INFINITE_PHYSMODELTEST`.

## How close it is

`infinite compare` against VCSL recordings (CC0), soft, medium and hard hits, one knob setting per
instrument fitted by search, patches rendered by the app (0 = identical, lower is closer):

| | flat rectangular plate (before) | domed plate | one real hit against another |
|---|---|---|---|
| suspended cymbal | 13.09 | 12.41 | 12.2 to 12.7 |
| gong | 14.17 | 13.53 | 13.1 to 13.4 (one pair 20) |

The domed fit had a wider search than the flat one had (several thousand tries against 600), and the
score moves by a few tenths with very small knob changes, so gains under about 0.5 are weak
evidence. The gong's soft hit improved a lot and its hard hit got worse.
