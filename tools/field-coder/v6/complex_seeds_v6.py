#!/usr/bin/env python3
"""Build rich, genuinely complex `v6` creation + adaptive-compute seed prompts.

Every prompt is:
  - formatted via the EXACT official `engine.build_messages(kind, ...)` contract
    (permanently preventing the v5.1 untagged-kind format swap!),
  - tagged with `mode`: `"think"` (deep multi-stage creation: DSP/3D/compositing math)
    or `"direct"` (fast crisp edits/tweaks: zero wasted thinking tokens),
  - written in real producer/technical-artist language (Hz, dB, Q, ms, MIDI, UV/NDC, radians),
  - strictly decontaminated against `bench_v1`, `dev_v1`, and all 120 `bench_v3` tasks.

Infinite, by Naman Soni (n1m21n), https://infinitedevices.org
"""
from __future__ import annotations

import json
import random
import re
import sys
from pathlib import Path
from typing import Any, Dict, List, Set

THIS_DIR = Path(__file__).resolve().parent
FC_DIR = THIS_DIR.parent
REPO_ROOT = FC_DIR.parents[1]
if str(FC_DIR) not in sys.path:
    sys.path.insert(0, str(FC_DIR))

import engine  # noqa: E402

BENCH_FILES = [
    REPO_ROOT / "docs" / "research" / "field-coder" / "data" / "bench_v3.json",
    REPO_ROOT / "docs" / "research" / "field-coder" / "data" / "bench_v1.json",
    REPO_ROOT / "docs" / "research" / "field-coder" / "data" / "dev_v1.json",
]

OUT_PATH = REPO_ROOT / "build" / "field-coder" / "v6" / "complex_seeds_v6.jsonl"


def _norm(s: str) -> str:
    return re.sub(r"[^a-z0-9]+", " ", s.lower()).strip()


def load_blocked_prompts() -> Set[str]:
    blocked: Set[str] = set()
    for p in BENCH_FILES:
        if not p.exists():
            continue
        data = json.loads(p.read_text(encoding="utf-8"))
        tasks = data.get("tasks", data) if isinstance(data, dict) else data
        for t in tasks:
            if isinstance(t, dict) and t.get("prompt"):
                blocked.add(_norm(str(t["prompt"])))
    return blocked


def _row(kind: str, domain: str, mode: str, prompt: str, checks: Dict[str, Any] | None = None,
         start_patch: str | None = None) -> Dict[str, Any]:
    ctx = {"current_patch": start_patch} if start_patch else None
    msgs = engine.build_messages(kind, prompt, context=ctx)
    return {
        "kind": kind,
        "domain": domain,
        "mode": mode,  # "think" (complex creation) | "direct" (fast tweak)
        "raw_prompt": prompt,
        "start_patch": start_patch,
        "checks": checks or {},
        "messages": msgs,
    }


def generate_seeds(seed: int = 20261220) -> List[Dict[str, Any]]:
    rng = random.Random(seed)
    rows: List[Dict[str, Any]] = []

    # ---- 1. Complex FIELD-SYNTH architectures (think mode) ----
    fm_ratios = [(1.0, 2.0, 3.0, 4.17), (1.0, 1.414, 2.756, 5.4), (0.5, 1.0, 3.01, 7.0), (1.0, 2.0, 5.0, 8.0), (1.0, 1.5, 2.0, 3.5)]
    for i, (r1, r2, r3, r4) in enumerate(fm_ratios):
        decay_ms = rng.choice([280, 450, 750, 1200, 1800, 2600])
        cutoff = rng.choice([1200, 1800, 2600, 3400, 4800, 6200])
        drive = rng.choice([1.4, 1.8, 2.2, 2.8])
        rows.append(_row(
            "field-synth", "sound", "think",
            f"Build a 4-operator FM instrument with carrier/modulator ratios {r1}, {r2}, {r3}, {r4}, velocity-scaled modulation index decaying over {decay_ms} ms, a resonant lowpass at {cutoff} Hz, soft drive {drive}, and tanh headroom capped below -1 dBFS.",
            {"audible": True, "no_clip": True},
        ))

    # West-Coast / Buchla wavefolder + LPG
    for fold_amt in (1.8, 2.5, 3.2, 4.0, 5.0):
        lpg_ms = rng.choice([140, 220, 360, 520, 850])
        sub_mix = rng.choice([0.15, 0.25, 0.35, 0.45])
        base_hz_bias = rng.choice([180, 260, 340, 480])
        rows.append(_row(
            "field-synth", "sound", "think",
            f"Design a West-Coast complex oscillator: sine carrier modulated by a 2:1 audio-rate modulator, triangle sub-oscillator at {int(sub_mix*100)}% mix, sinusoidal wavefolder (drive={fold_amt}) driven by an envelope, vactrol-style lowpass gate decaying over {lpg_ms} ms toward {base_hz_bias} Hz, and safe tanh output scaling <= -1.5 dBFS.",
            {"audible": True, "no_clip": True},
        ))

    # Supersaw + detuned voices + ZDF-style 4-pole ladder filter
    for voices, cents in [(5, 9), (5, 18), (7, 12), (7, 24), (3, 14), (5, 27)]:
        cut = rng.choice([420, 680, 950, 1400, 2200, 3200])
        res = rng.choice([0.35, 0.55, 0.72, 0.85])
        atk = rng.choice([4, 15, 45, 120, 260])
        rows.append(_row(
            "field-synth", "sound", "think",
            f"Create a {voices}-voice detuned supersaw synth ({cents} cents spread) using polyBLEP-like anti-aliased ramps, a nonlinear 4-pole ladder lowpass starting at {cut} Hz (resonance {res}), {atk} ms attack envelope routed to cutoff, and normalized stereo/mono output safe below 0 dBFS.",
            {"audible": True, "no_clip": True},
        ))

    # Physical modeling: Karplus-Strong, kick, snare, hat, bowed/blown, formant
    phys_specs = [
        "Synthesize an analog 808/909 hybrid kick drum: pitch-swept sine starting at 165 Hz dropping exponentially to 48 Hz in 65 ms, short 6 ms noise click transient highpassed around 2400 Hz, gentle tube saturation (drive 1.9), and clean -3 dBFS headroom.",
        "Synthesize a crisp analog snare: dual detuned membrane sines (185 Hz and 312 Hz) decaying in 110 ms, bandpass noise wires centered at 2800 Hz (decay 190 ms), subtle transient punch, and tanh limiter.",
        "Synthesize a metallic closed/open hi-hat from 6 inharmonic square ratios (205, 304, 369, 522, 613, 800 Hz scaled with pitch), highpassed at 6200 Hz, dual-stage decay controlled by a decay param [0.04, 0.45] s, safe below -2 dBFS.",
        "Build a phase-distortion acid bass synth: piecewise-warped cosine phase driven by a resonant filter envelope (peak 3600 Hz, decay 180 ms, Q-style feedback 0.82), asymmetric soft clipping, accent gain boost, and anti-clipping tanh scaling.",
        "Create a formant vocal pad: band-limited sawtooth fed into 3 parallel bandpass resonators tuned to vowel formants (F1=500 Hz, F2=1500 Hz, F3=2600 Hz) with a slow 0.25 Hz morphing LFO and gentle amplitude envelope, peak below -3 dBFS.",
        "Build a hard-sync screaming lead: master phasor at freq resetting a slave sawtooth tuned via a sync ratio param [1.5, 6.0] swept by a 320 ms envelope, plus a resonant lowpass at 4200 Hz and soft tanh saturation.",
        "Create a sub-harmonic bass instrument: fundamental sine + octave-down (-12 st) divide-down square lowpassed at 140 Hz + fifth (+7 st) soft triangle at 18% level, slight analog drift LFO (0.3 Hz, 4 cents), peak <= -2 dBFS.",
        "Design a 6-drawbar additive organ (harmonics 0.5, 1, 2, 3, 4, 6) with key-click transient (5 ms bandpass burst), gentle vibrato (5.4 Hz, 10 cents), Leslie-style slow/fast amplitude-phase modulation, and soft clipping below -1 dBFS.",
        "Build a metallic FM cowbell/percussion voice: two detuned square oscillators at 1.0x and 1.48x frequency ring-modulated together, bandpass filtered around 800 Hz, snappy 2 ms attack / 260 ms exponential decay, tanh headroom.",
        "Create a bowed-glass ambient drone synth: three slightly inharmonic sine partials (1.0, 2.76, 5.40) with slow 400 ms attack, breathing amplitude tremolo (0.18 Hz), subtle stereo phase offset / shimmer saturation, clean peak <= -3 dBFS.",
        "Build a plucked clavinet-style synth: phase-modulated triangle + pulse with 0.22 duty cycle, snappy 85 ms resonant bandpass sweep from 3800 Hz down to 650 Hz, woody body emphasis at 420 Hz, and clean tanh output.",
        "Design a dub-techno minor chord stab synth: 4 internal oscillator voices tuned to root, +3 st, +7 st, +10 st (minor 7th) using detuned saws, 1-pole+2-pole warm lowpass sweeping 2400 Hz -> 280 Hz over 340 ms, tanh saturation, peak <= -2 dBFS.",
    ]
    for _ in range(3):
        for spec in phys_specs:
            rows.append(_row("field-synth", "sound", "think", spec, {"audible": True, "no_clip": True}))

    # ---- 2. Complex FIELD-EFFECT DSP (think mode) ----
    fx_specs = [
        "Build a warm analog tape saturator effect: gentle pre-emphasis tilt (+2 dB above 2.5 kHz), asymmetric tanh/cubic hysteresis curve driven by param drive [1.0, 6.0], compensating de-emphasis lowpass at 9 kHz, DC blocker, and dry/wet mix.",
        "Build a dynamic transient shaper effect: dual fast (3 ms) vs slow (45 ms) absolute envelope followers on `in`, attack boost/cut param [-1, 1], sustain shaping, soft knee limiter via tanh, never exceeding 0 dBFS.",
        "Build a 4-stage allpass barberpole-style phaser effect: LFO sweeping corner frequencies logarithmically from 220 Hz to 3200 Hz, adjustable resonance feedback clamped to [-0.85, 0.85], DC-safe state updates, dry/wet blend.",
        "Build a lush modulated flanger/chorus effect using a short circular state-free/interpolated delay approximation or multi-tap phase-shifted allpass comb network, rate param [0.1, 4.0] Hz, depth param [0.0, 1.0], feedback clamped <= 0.8, wet/dry mix.",
        "Build a bitcrusher + sample-rate reducer effect: sample-and-hold decimation controlled by param downsample [1.0, 24.0], bit-depth quantization param [2.0, 16.0] bits, post lowpass anti-aliasing filter at 7 kHz, dry/wet mix.",
        "Build a 3-band tilt/DJ isolator EQ effect: 220 Hz low shelf, 1.2 kHz peaking mid (Q=0.9), and 5.5 kHz high shelf implemented cleanly via biquad/SVF states with clamped coefficients for stability, output soft-clipped below -0.5 dBFS.",
        "Build a resonant acid lowpass + overdrive effect: 24 dB/oct cascaded nonlinear SVF/ladder filter (cutoff [80, 9000] Hz, res [0.0, 0.92]), input drive [1.0, 5.0] saturating inside the feedback loop, auto-makeup gain.",
        "Build a musical bus compressor / glue limiter effect: RMS-like envelope follower (attack 10 ms, release 140 ms), threshold param [-36, -6] dB, ratio [1.5, 8.0], soft-knee gain reduction, makeup gain, final safety tanh clamp.",
        "Build a harmonic exciter / air enhancer effect: highpass split at 3200 Hz, odd+even asymmetric soft saturation to synthesize crisp upper harmonics, blend param [0.0, 0.8] added back cleanly to `in` with DC block.",
        "Build a rhythmic sidechain-style pump / autopan-tremolo effect: tempo-synced or Hz rate [0.5, 8.0] Hz producing a smooth curved ducking envelope (shape param [0.2, 2.0]) applied to `in` with dry/wet depth control.",
        "Build a ring-modulator + frequency-shifter-style sci-fi effect: carrier sine tuned [20, 2000] Hz with subtle feedback FM index, post bandpass warmth filter, wet/dry mix and tanh limiter.",
        "Build a sub-harmonic generator / bass enhancer effect: isolate input below 130 Hz with 2-pole lowpass, zero-crossing/envelope-tracked octave-down divider blended under `in`, highpass rumble guard at 28 Hz.",
    ]
    for mult in (1.0, 1.2, 0.8):
        for spec in fx_specs:
            suffix = "" if mult == 1.0 else f" Target slightly {'tighter' if mult < 1 else 'warmer'} response (scale time constants by {mult:.1f}x)."
            rows.append(_row("field-effect", "sound", "think", spec + suffix, {"audible": True, "no_clip": True}))

    # ---- 3. Complex SPECTRAL-FIELD (STFT bin domain, think mode) ----
    spec_fx = [
        "Create a spectral tilt EQ in the STFT bin domain: boost or attenuate each bin smoothly in dB/oct around a 1 kHz pivot using `freq`, param tilt [-6, 6], preserve phase, clamp gain to prevent clipping.",
        "Create a spectral harmonic comb / resonator: modulate bin `mag` periodically along `freq` or bin index with param spacing [80, 600] Hz and sharpness [0.5, 6.0], preserving musical phase.",
        "Create a spectral noise-gate / denoiser: attenuate bins whose `mag` falls below param thresh [0.001, 0.15] using a smooth knee (no harsh gating clicks), leaving strong partials intact.",
        "Create a spectral bandpass / telephone voice processor: keep energy tightly between params low_hz [150, 800] and high_hz [1800, 6000] with smooth dB-per-octave skirts.",
        "Create a spectral metallic robotizer / phase quantizer: blend `phase` toward quantized increments while subtly boosting odd-band magnitudes between 400 Hz and 4000 Hz.",
        "Create a spectral shimmer / upper-air exciter: gently lift harmonic bins above 3500 Hz proportional to local magnitude squared (clamped safely <= 3.0x), leaving bass below 200 Hz untouched.",
        "Create a spectral notch / whistle killer: carve narrow smooth Gaussian notches at param f1 [200, 3000] Hz and its 2nd harmonic 2*f1 with depth param [0.0, 1.0] and Q-width control.",
        "Create a spectral stereo-like / odd-even harmonic contrast processor: emphasize even/odd ratio based on normalized frequency position, keep RMS balanced.",
    ]
    for s in spec_fx * 2:
        rows.append(_row("spectral-field", "sound", "think", s, {"compiled": True}))

    # ---- 4. Complex FIELD-NOTES (algorithmic music theory, think mode) ----
    note_specs = [
        "Build a Euclidean E(5,16) polyrhythmic bassline generator in D minor (MIDI root 50), alternating root/b3/5/b7 with velocity accent on step 0 and subtle 16th-note swing.",
        "Build a 4-bar generative melodic arpeggiator in F# Dorian using a rising-falling motif, shifting octaves on bar 3, humanizing velocity between 0.55 and 0.95, and gating rest probability via param density [0.3, 1.0].",
        "Build a polyrhythmic 3-against-4 melodic sequencer in C Lydian: lower voice plays root/fifth pedal every 4 steps, upper voice cycles sparkling #4/5/7/9 intervals every 3 steps.",
        "Build a breakbeat/syncopated trigger pattern emitter on MIDI notes 36 (kick), 38 (snare), 42 (hat): ghost-note snares at velocity 0.35 on steps 7 and 14, offbeat hats with accented 8th notes.",
        "Build a chord-progression voice-leader cycling i -> VI -> III -> VII in A minor (MIDI 57), emitting 4-note voicings every 16 ticks with slight strum timing/velocity taper.",
        "Build a call-and-response techno motif generator in E Phrygian: dense rhythmic stabs on bars 1-2 followed by sparse high-register answer notes on bars 3-4.",
    ]
    for s in note_specs * 3:
        rows.append(_row("field-notes", "sound", "think", s, {"compiled": True}))

    # ---- 5. Complex EQUATION synth (think mode) ----
    eq_specs = [
        "Write an additive church-bell equation with fundamental plus partials at 2.0, 2.756, 4.07, and 5.40 weighted by decaying amplitude ratios, scaled cleanly <= 0.45.",
        "Write a bright FM brass-style equation using single-expression nested sine phase modulation modulated by env/time, scaled safely <= 0.45.",
        "Write a pulse-width-like odd-harmonic hollow clarinet equation combining harmonics 1, 3, 5, 7 with alternating signs and 1/n^1.3 rolloff, scaled <= 0.45.",
        "Write a metallic ring-modulated dual-carrier equation blending carrier ratio 1.0 and 1.618 (golden ratio) with smooth envelope taper.",
        "Write a rich detuned unison saw-approximation equation summing 5 odd/even harmonics with tiny phase offsets for chorused warmth.",
    ]
    for s in eq_specs * 3:
        rows.append(_row("equation", "sound", "think", s, {"audible": True, "no_clip": True}))

    # ---- 6. Complex VISUAL: FIELD-PIXEL, FORMULA, SKETCH (think mode) ----
    px_specs = [
        "Render an animated 2D raymarched/SDF sci-fi tunnel using domain-warped fBm noise, concentric cyan (#00E5FF) and deep indigo (#0D0A2E) neon rings, subtle radial glow, and vignette — non-black high-contrast frame.",
        "Render a fluid domain-warped plasma marble using 3-octave trigonometric fBm warping, warm amber/coral/teal cosine palette, smooth contrast curve, animated slowly over `t`.",
        "Render a crisp audio-reactive-ready radial kaleidoscope mandala: 8-fold polar symmetry, crisp smoothstep SDF petals, chromatic hue shift radiating outward, vibrant saturated colors on dark slate background.",
        "Render a procedural CRT halftone retro poster: bold diagonal color bands, subtle scanline modulation, circular dot-matrix halftone pattern, mild chromatic RGB horizontal offset, balanced luminance.",
        "Render a Voronoi cellular caustic light field (like underwater sunlight): distance-to-feature-edge glowing cyan-white filaments moving organically over deep ocean blue.",
        "Render a multi-layered parallax starfield + glowing atmospheric horizon sun with horizontal retro-synthwave slice cutouts and warm magenta/orange gradient sky.",
        "Render a geometric Bauhaus animated grid composition: subdivided square tiles randomly rotating/scaling quarter-circles, triangles, and bars in cobalt, vermilion, cream, and charcoal.",
        "Render a smooth signed-distance-field metaball cluster: 4 orbiting circles blended via polynomial smooth-min (`smin`), shaded with faux-specular rim light and glossy gradient.",
    ]
    for s in px_specs * 3:
        rows.append(_row("field-pixel", "visual", "think", s, {"non_black": True, "has_detail": True}))

    fm_specs = [
        "Create a Formula GLSL shader body drawing glowing concentric interference ripples centered at (0.5, 0.5) using cyan and magenta cosine palette, smooth anti-aliased edges, animated over time.",
        "Create a Formula GLSL shader body rendering a sharp rotating 6-pointed star SDF with soft outer neon bloom and dark navy background.",
        "Create a Formula GLSL shader body drawing dual orbiting glowing plasma spheres blended with smooth-minimum shading and warm gold/violet gradient.",
        "Create a Formula GLSL shader body rendering crisp diagonal barber-pole neon stripes modulated by a gentle radial sine wave twist.",
        "Create a Formula GLSL shader body drawing an aspect-corrected white double-ring crosshair reticle with tick accents on deep charcoal.",
        "Create a Formula GLSL shader body rendering animated polar spiral arms with vibrant orange-to-teal hue gradient and smooth vignette.",
    ]
    for s in fm_specs * 3:
        rows.append(_row("formula", "visual", "think", s, {"non_black": True, "has_detail": True}))

    sk_specs = [
        "Write an Infinite Sketch `draw(t)` script drawing a vibrant 16-bar circular radial audio spectrum ring rotating slowly over time on a dark midnight background.",
        "Write an Infinite Sketch `draw(t)` script creating a layered kinetic typography-style geometric grid of pulsing concentric arcs in coral, cream, and electric teal.",
        "Write an Infinite Sketch `draw(t)` script animating 12 orbiting planets/nodes connected by subtle translucent constellation lines with glowing cores.",
        "Write an Infinite Sketch `draw(t)` script drawing a flowing Lissajous ribbon curve trail modulated by harmonic phase ratios (3:4) in vivid cyan and magenta.",
        "Write an Infinite Sketch `draw(t)` script creating a bold minimalist op-art wave field of horizontal lines displaced by a traveling Gaussian bell.",
    ]
    for s in sk_specs * 3:
        rows.append(_row("sketch", "visual", "think", s, {"non_black": True, "has_detail": True}))

    # ---- 7. Complex 3D: FIELD-PRIMITIVE, FIELD-MODIFIER, SKETCH3D (think mode) ----
    pr3_specs = [
        "Create a Field Primitive parametric twisted ribbon/mobius-like torus strip with clean analytic/finite-difference surface normals `N`, UV coordinates, and iridescent cyan-to-magenta vertex color `Cd`.",
        "Create a Field Primitive animated ripple heightfield / egg-crate wave terrain (freq=2.6, amp=0.45, speed=1.8) with properly recomputed normals `N` and warm sunset elevation coloring `Cd`.",
        "Create a Field Primitive golden-angle spiral shell / nautilus surface with logarithmic radial growth, smooth outward normals, and pearlescent ivory-to-gold gradient.",
        "Create a Field Primitive faceted low-poly crystalline spire / geodesic-like displaced sphere with radial harmonic ridges and cool cobalt-teal shading.",
        "Create a Field Primitive parametric double-helix DNA-like intertwined tube/ribbon pair rotating gracefully over time with contrasting coral and cyan vertex colors.",
    ]
    for s in pr3_specs * 3:
        rows.append(_row("field-primitive", "3d", "think", s, {"non_black": True, "has_detail": True}))

    mod3_specs = [
        "Write a Field Modifier that twists geometry around the Y axis proportional to height `P.y` (param twist [0.5, 4.0] rad) AND softly flares/tapers the X/Z radius at the top, recomputing approximate normals cleanly.",
        "Write a Field Modifier applying an organic animated 3D curl/trig ripple displacement along vertex normal `N` driven by `t`, coloring peaks bright amber and valleys deep indigo via `Cd`.",
        "Write a Field Modifier bending geometry into a smooth arch along the X/Z plane using a safe curvature param (avoiding divide-by-zero when bend approaches 0), preserving clean shading.",
        "Write a Field Modifier applying spherical inflation/bulge pulsing with `t` and a vertical metallic-sunset color ramp along normalized `P.y`.",
        "Write a Field Modifier creating stepped terraced quantization along `P.y` with subtle glowing neon-cyan edge highlights where `P.y` crosses terrace bands.",
    ]
    for s in mod3_specs * 3:
        rows.append(_row("field-modifier", "3d", "think", s, {"non_black": True, "has_detail": True}))

    sk3_specs = [
        "Write a Sketch 3D `draw(t)` script assembling a detailed rotating mechanical orrery: central glowing amber sun sphere, 3 tilted orbital rings, and 5 orbiting metallic/colored planets with tiny moons.",
        "Write a Sketch 3D `draw(t)` script constructing a parametric (3,5) torus knot out of smoothly oriented glowing cylinders/tubes spiraling over time in vibrant electric cyan and violet.",
        "Write a Sketch 3D `draw(t)` script building an architectural Brutalist floating tower cluster: 16 arranged rectangular columns oscillating gently in height like a 3D equalizer.",
        "Write a Sketch 3D `draw(t)` script creating an articulated stylized robot/mech torso rig using hierarchical push/pop transforms: torso box, tilting head with visor glow, and gently swinging shoulder-elbow arms.",
        "Write a Sketch 3D `draw(t)` script building a swirling 3D helix staircase of 28 glowing floating glass steps ascending around a slender central pillar.",
    ]
    for s in sk3_specs * 3:
        rows.append(_row("sketch3d", "3d", "think", s, {"non_black": True, "has_detail": True}))

    # ---- 8. Complex GRAPH / .inf full audiovisual worlds (think mode) ----
    inf_specs = [
        "Build a complete audiovisual `.inf` patch: an Oscillator feeding through a resonant filter/audio chain to Output, paired with a visual Shape -> Effects bloom -> Utility Output chain.",
        "Build a complete 3D `.inf` patch: a 3D primitive/geometry node rendered through Render 3D with tasteful camera/material params, piped into Effects bloom and Utility Output.",
        "Build a clean compositing `.inf` patch: Source Noise -> Compositing threshold -> Effects bloom -> Compositing gradientmap -> Utility Output with rich contrasting shadow/highlight colors.",
        "Build an audio-reactive visuals `.inf` patch combining a Source generator, Compositing transform/kaleidoscope or displacement, Effects glow/bloom, and Utility Output.",
    ]
    for s in inf_specs * 3:
        rows.append(_row("inf", "graph", "think", s, {"compiled": True}))

    # ---- 9. DIRECT-MODE FAST TWEAKS (~18% of dataset: adaptive compute!) ----
    direct_tweaks = [
        ("field-effect", "sound", "Simple 1-pole lowpass filter with param cutoff [100, 8000] Hz (default 600 Hz) filtering `in` cleanly to `out`."),
        ("field-effect", "sound", "Simple soft-clipper with param drive [1.0, 5.0] using tanh saturation and -1 dB safety makeup scaling."),
        ("field-effect", "sound", "Simple stereo/mono gain trimmer with param gain_db [-36, 6] converted properly via pow(10, gain_db / 20)."),
        ("field-synth", "sound", "Simple sine wave synth with smooth 5 ms attack/release gate envelope and 0.45 peak output scale."),
        ("field-synth", "sound", "Simple pulse-width oscillator with param width [0.1, 0.9] scaled safely to 0.4 * gate."),
        ("field-synth", "sound", "Simple sawtooth bass synth (ph - floor(ph)) through a 900 Hz 1-pole lowpass, peak <= 0.45."),
        ("field-pixel", "visual", "Horizontal red-to-blue smooth gradient across `uv.x`."),
        ("field-pixel", "visual", "Crisp white circle of radius 0.3 centered at (0.5, 0.5) on pure black, aspect-corrected."),
        ("field-pixel", "visual", "Animated diagonal white-and-cobalt stripes scrolling horizontally with `t`."),
        ("formula", "visual", "Crisp white ring of radius 0.38 centered on black."),
        ("formula", "visual", "Vertical sunset gradient from warm orange at bottom to deep violet at top."),
        ("field-modifier", "3d", "Scale vertex Y coordinate by a param height [0.5, 2.5] while preserving X and Z."),
        ("field-modifier", "3d", "Color geometry using normalized Y height ramp from deep blue to bright cyan."),
        ("field-primitive", "3d", "A vibrant teal 3D sphere of radius 1.0 with unit normals."),
        ("sketch3d", "3d", "A rotating warm coral cube beside a smaller cyan sphere."),
        ("sketch", "visual", "Three pulsing vertical neon green equalizer bars on black."),
        ("equation", "sound", "Simple warm fundamental + soft 2nd harmonic (0.25) sine equation scaled <= 0.4."),
        ("spectral-field", "sound", "Simple spectral high-cut silencing bins above param cutoff [400, 12000] Hz."),
    ]
    for _ in range(3):
        for kind, domain, p in direct_tweaks:
            rows.append(_row(kind, domain, "direct", p, {"compiled": True}))

    # ---- Decontamination gate ----
    blocked = load_blocked_prompts()
    clean: List[Dict[str, Any]] = []
    dropped = 0
    for r in rows:
        if _norm(r["raw_prompt"]) in blocked:
            dropped += 1
            continue
        clean.append(r)

    OUT_PATH.parent.mkdir(parents=True, exist_ok=True)
    with open(OUT_PATH, "w", encoding="utf-8") as f:
        for r in clean:
            f.write(json.dumps(r, ensure_ascii=False) + "\n")

    print(f"Wrote {len(clean)} v6 seeds -> {OUT_PATH} (dropped {dropped} benchmark overlaps)")
    return clean


if __name__ == "__main__":
    seeds = generate_seeds()
    from collections import Counter
    print("Modes:", Counter(r["mode"] for r in seeds))
    print("Kinds:", Counter(r["kind"] for r in seeds))
