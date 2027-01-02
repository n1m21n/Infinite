# Prior Art: Adaptive Antiderivative Antialiasing vs. Oversampling for Multi-Stage Saturators

Date: 2027-01-02
Slug: `adaptive-adaa`
Clean-room policy: primary published papers and public technical documentation only.

## Opened and Verified Sources

| Citation | Key Result | Gap Relevant to Infinite |
|---|---|---|
| J. D. Parker, V. Zavalishin, E. Le Bivic, *"Reducing the Aliasing of Nonlinear Waveshaping Using Continuous-Time Convolution"*, Proc. DAFx-16, Brno, 2016 | Introduces first- and second-order antiderivative antialiasing (ADAA1/ADAA2) by convolving a piecewise-linear continuous-time signal with rectangular/triangular kernels analytically, plus feedback-loop extensions. | Single memoryless waveshaper; does not measure multi-stage serial/parallel/3-band/feedback CPU-vs-aliasing Pareto curves on modern ARM64 hardware. |
| S. Bilbao, F. Esqueda, J. D. Parker, V. Välimäki, *"Antiderivative Antialiasing for Memoryless Nonlinearities"*, IEEE Signal Processing Letters, 24(7):1049–1053, 2017 | Formalizes ADAA1/ADAA2 via continuous-time convolution, derives ill-conditioning fallback thresholds for small $|\Delta x|$, and characterizes high-frequency rolloff and aliasing attenuation versus oversampling. | Analyzes single waveshapers; cascaded chains break the piecewise-linear assumption between stages unless composed analytically or numerically. |
| M. Holters, *"Antiderivative Antialiasing for Stateful Systems"*, Proc. DAFx-19, Birmingham, 2019 | Extends ADAA to stateful ODE/WDF circuits using continuous-time integration across state transitions. | Focuses on stateful analog circuits rather than modular multi-stage waveshaper graphs with selectable routings (serial, parallel, mid-side, 3-band, feedback). |
| R. A. Valenzuela, A. G. Constantinides, *"Digital signal processing schemes for efficient interpolation and decimation"*, IEE Proc. G, 130(6):225–235, 1983 | Closed-form elliptic polyphase allpass half-band structure ($H(z) = (A_0(z^2) + z^{-1} A_1(z^2))/2$) used by Infinite's `MinPhaseOversampler`. | Fixed-factor design; does not analyze adaptive factor switching with constant latency padding for modular nonlinear chains. |
| Infinite `docs/research/aliasing-aware-field` (internal study) | Attempted automatic static aliasing prediction for arbitrary user-written Field kernels; published as a negative result because static polynomial degree over-estimates aliasing on bounded saturators. | Looked at arbitrary Field IR rather than fixed, known-curve saturator stages (`tube, tape, diode, fold, rectify, crush`) with exact analytic antiderivatives and active transition bounds. |

## Summary of Gap

No published study maps the empirical **aliasing-floor (ANR in dB) vs. CPU-cost (ns/sample)** Pareto frontier across `(oversampling factor 1×/2×/4×/8×) × (method: Raw, ADAA1, Composite Gauss-Legendre ADAA2 with 4/8 quadrature points)` for a modular 3-stage saturator covering all 6 common curves and 5 routings (`serial, parallel, mid-side, 3-band, feedback`), nor tests whether a fixed-latency adaptive policy holds on a held-out corpus of culturally diverse harmonic-dense musical signals (acid 303 sweeps, vocal formants, tanpura/sitar-like inharmonic drones, tabla/snare transients, and polyphonic chords) on an 8 GB ARM64 laptop.
