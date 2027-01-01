# Prior art: lock-free STFT bin-kernel VM with automatic phase-mode selection

Searched 2027-01-01: four web searches (published papers and official user documentation), this repo. `OPENED (part)` = fetched and read by summary/documentation excerpt. `Seen in search only (do not cite as verified)` = title only. Absence in a search is not proof of absence.

| Source | Status | What it shows | What it leaves open |
|---|---|---|---|
| Laroche & Dolson, *"Improved phase vocoder time-scale modification of audio"*, IEEE Trans. Speech Audio Process. 7(3):323–332, May 1999 (DOI: 10.1109/89.759041) | OPENED (part) | Explains horizontal/vertical phase incoherence ("phasiness") in STFT phase vocoders and introduces identity/scaled peak phase-locking across adjacent bins belonging to the same spectral peak | Algorithm specification only; not a user-programmable bin-kernel language or automatic mode selector |
| Cycling '74 Max/MSP `pfft~`, `fftin~`, `fftout~`, and `gen~` inside `pfft~` (official documentation) | OPENED (part) | Automates STFT windowing, overlap-add, and FFT/IFFT framing around a user subpatch; `gen~` compiles per-bin code inside `pfft~` | User explicitly wires Cartesian/polar conversion (`cartopol~`/`poltocar~`) and phase handling; does not statically infer raw vs. phase-vocoder synthesis mode from written registers |
| Csound streaming phase vocoder (`pvs` / `fsig`, `pvsanal`, `pvsynth`; Richard Dobson & Victor Lazzarini) | OPENED (part) | Real-time streaming frequency-domain signal type (`fsig`) with built-in analysis/resynthesis opcodes (`pvsanal`, `pvsynth`, `pvshift`, `pvscale`, `pvscross`, `pvsifd`) | Opcode-graph model over predefined `pvs*` units rather than a user-written per-bin register VM with automatic synthesis-mode inference |
| SuperCollider `PV_ChainUGen` (`pvcalc`, `pvcollect`, `pvcalc2`, `UnpackFFT` / `PackFFT`, official documentation) | OPENED (part) | Lets users write custom per-bin magnitude/phase functions in a SynthDef; returning magnitudes alone leaves phases unchanged | Compiles language-side bin graphs via `UnpackFFT`/`PackFFT` demand-rate UGens (higher overhead at large FFT sizes) and operates on raw magnitude/phase without automatic peak-locked phase-vocoder inference |

## Already in Infinite

`SpectralFieldEngine` and `AudioSpectralFieldNode` (`src/core/field/`, `src/nodes/`) run a pre-allocated, lock-free `SampleProgram` register VM per bin over a 75%-overlap Hann STFT ($N \in \{512, 1024, 2048, 4096, 8192\}$), with double-buffered `BinAt` / `state.at(k)` reads and static write-set inspection (`phase` $\in W$ → raw mode; otherwise vocoder mode with peak phase-locking).

## New here, stated narrowly

Not new: streaming 75%-overlap STFT audio effects, peak phase-locking (Laroche & Dolson 1999), user-programmable per-bin spectral processing (`pfft~`+`gen~`, `pvcalc`).
Not found: a single lock-free per-bin register VM that statically inspects a user kernel's written-register set to switch between raw `(mag, phase)` resynthesis and peak-locked phase-vocoder synthesis automatically, with measured zero-allocation and identity-SNR guarantees across FFT sizes.
