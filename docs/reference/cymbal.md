# Cymbal (cymbals and gongs)

A thin plate that bends nonlinearly (Foppl-von Karman). A note strikes it and sets its size: the
lowest mode is the note's pitch. Soft hits ring like a linear plate; hard hits glide in pitch and
push energy up into a crash. One plate per node: hits pile up on what is still ringing.

Knobs: position (centre to edge), hardness, crash (how far a full-velocity hit bends it), tune,
decay, damp, volume. Factory presets: Crash Cymbal, Ride Cymbal, Gong, Small Gong, Choked Splash.

## The solver (`src/audio/dsp/PlateKernel.h`)

Rectangular, simply supported plate (sides 1.37:1), 120 sine modes. The products in the plate
equations are formed on a grid and projected back (pseudospectral). Time stepping uses a scalar
auxiliary variable: each step is explicit, the discrete energy cannot grow however hard the hit,
and a small correction keeps the auxiliary variable from drifting. The linear part of each mode is
exact. The output passes a fixed two-pole high-pass at 2.5 times the lowest mode, since a disc
radiates its low modes weakly.

The equations, boundary conditions, grid rule and time stepping follow Zheleznov and Bilbao,
arXiv 2608.06139 (CC BY 3.0). The paper's hosts were not reachable while building; its equations
were passed on by a coordinating session that had read it, and the solver was not compared with the
authors' results or code. Differences: 120 modes instead of their 127 to 1027, and the decay is set
by two times (low and high), not by their two loss constants.

When one step a sample cannot resolve a hit (too hard for its pitch), the plate locks into a
sample-to-sample zigzag and goes quiet while still holding the energy. So modes stop at a fifth of
the sample rate (9.6 kHz at 48 kHz), the strike is limited more the higher the pitch (from about
E3 up, the hardest hits crash less), and the lowest mode stops at 600 Hz. `plate check` sweeps
pitches, strengths and repeated hits for this. Retuning or bending a ringing plate far upward is
not covered by the sweep.

## Checks and cost

`cmake -S tools/plate -B build-plate && cmake --build build-plate && build-plate/plate check`
(energy, soft-hit linearity, upward spread, psi drift); `plate bench` for CPU cost. One plate at
120 modes, measured on GitHub runners: about 26 % of one core on Apple Silicon, 34 % on Linux,
51 % on Windows (one run each; the runners vary). It costs nothing once it has rung down. The node's own checks are in
`INFINITE_PHYSMODELTEST`.

## Limits

A flat rectangular plate is not a domed disc: its mode layout differs from a real cymbal's or
gong's. At cymbal sizes 120 modes end around 7-9 kHz, so the top shimmer of a real cymbal is
missing. Gongs that swell after the strike do not.
