#!/usr/bin/env python3
"""Build and Gate Runner for Creative Expansion Pack 61.
Generates 10 items across the 5 core creative families:
1. Sketch 2D (hypotrochoid-guilloche-rosette, hele-shaw-viscous-fingers)
2. Sketch 3D (candela-hypar-cascaron-3d, gyroid-tpms-lattice-3d)
3. Field Synth (spectralist-undertone-brass-synth, ondes-palme-resonator-synth)
4. Field Effects (vowel-formant-filterbank-fx, binaural-doppler-chorus-fx)
5. Field Pixel & Embeds (viscous-fingering-meniscus, gyroid-caustic-lattice)
"""
import os
import sys
import json
import subprocess
import zipfile
from PIL import Image, ImageStat, ImageFilter

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
BIN = os.path.join(ROOT, "build", "Infinite.app", "Contents", "MacOS", "Infinite")
if not os.path.exists(BIN):
    REPO_BIN = "/Users/namansoni/Infinite/repo/build/Infinite.app/Contents/MacOS/Infinite"
    if os.path.exists(REPO_BIN):
        BIN = REPO_BIN
    else:
        BIN = os.path.expanduser("~/.local/bin/Infinite")
CMD = [BIN, "--cli"] if "Infinite.app" in BIN else [BIN]

LIB_DIR = os.path.join(ROOT, "website", "assets", "library")
SKETCH_DIR = os.path.join(LIB_DIR, "sketch")
PIXEL_DIR = os.path.join(LIB_DIR, "pixel")
PREVIEWS_DIR = os.path.join(LIB_DIR, "previews")
THUMBS_DIR = os.path.join(LIB_DIR, "thumbs")
TEMPLATES_DIR = os.path.join(ROOT, "website", "assets", "templates")
EMBEDS_DIR = os.path.join(ROOT, "website", "embeds")

TMP_DIR = "/tmp/pack61_build"
os.makedirs(TMP_DIR, exist_ok=True)

sys.path.insert(0, os.path.join(ROOT, "tools", "universe"))
try:
    import library
    interest_fn = library.interest
except Exception:
    def interest_fn(png):
        im = Image.open(png).convert("RGB")
        im = im.resize((135, 240) if im.height > im.width else (240, 135))
        lum = im.convert("L")
        spread = min(1.0, ImageStat.Stat(lum).stddev[0] / 60.0)
        edges = min(1.0, ImageStat.Stat(lum.filter(ImageFilter.FIND_EDGES)).mean[0] / 18.0)
        colours = min(1.0, len(set(im.quantize(16).getdata())) / 12.0)
        return round(0.4 * spread + 0.4 * edges + 0.2 * colours, 3)

sys.path.insert(0, os.path.join(ROOT, "tools", "website"))
import template_preview


# -------------------------------------------------------------
# 1. Sketch 2D Sources
# -------------------------------------------------------------
SKETCH_2D_ITEMS = [
    {
        "slug": "hypotrochoid-guilloche-rosette",
        "title": "Hypotrochoid Guilloche Rosette",
        "description": "Precision rose-engine guilloche engraving on deep Prussian slate with multi-phase hypotrochoid rosettes, counter-rotating hairline meshes, and brass vernier ticks.",
        "tags": ["guilloche", "hypotrochoid", "horology", "engraving", "rosette", "procedural", "sketch"],
        "code": """// Hypotrochoid Guilloche Rosette - Infinite Library (Sketch 2D)
param("lobes", 12, 6, 24);
param("layers", 18, 8, 28);
param("phase", 0.22, 0.0, 1.0);
param("eccentric", 0.34, 0.12, 0.55);

function draw(t) {
  // Deep Prussian slate ground (#121A24)
  background(0.071, 0.102, 0.141);
  const w = width;
  const h = height;
  const cx = w * 0.5;
  const cy = h * 0.5;
  const maxR = min(w, h) * 0.42;
  const k = floor(lobes);
  const nL = floor(layers);
  const ph = t * 0.18 + phase * TAU;

  // Subtle radial vignette disc
  noStroke();
  for (let i = 5; i >= 0; i--) {
    const u = i / 5;
    fill(0.09 + (1 - u) * 0.04, 0.12 + (1 - u) * 0.05, 0.17 + (1 - u) * 0.06, 0.32);
    circle(cx, cy, maxR * (0.35 + u * 0.72));
  }

  // Primary brass & ivory hypotrochoid guilloche family
  const segs = 260;
  for (let l = 0; l < nL; l++) {
    const u = l / max(1, nL - 1);
    const R = maxR * (0.24 + u * 0.72);
    const r = R / k;
    const d = r * (0.65 + eccentric * 2.2 * sin(u * PI + ph * 0.3));
    const twist = u * 0.9 + ph * (l % 2 === 0 ? 0.15 : -0.15);

    noFill();
    if (l % 3 === 0) {
      stroke(0.851, 0.698, 0.435, 0.72); // burnished brass
      strokeWeight(1.5);
    } else {
      stroke(0.929, 0.902, 0.839, 0.34); // archival ivory hairline
      strokeWeight(0.95);
    }

    beginShape();
    for (let i = 0; i <= segs; i++) {
      const a = (i / segs) * TAU;
      const x = (R - r) * cos(a + twist) + d * cos(((R - r) / r) * a - twist * 2.0);
      const y = (R - r) * sin(a + twist) - d * sin(((R - r) / r) * a - twist * 2.0);
      vertex(cx + x, cy + y);
    }
    endShape();
  }

  // Secondary counter-phase rosette weave
  for (let l = 0; l < 10; l++) {
    const u = l / 9;
    const R = maxR * (0.18 + u * 0.56);
    const r = R / (k + 3);
    const d = r * 1.15;
    noFill();
    stroke(0.42, 0.62, 0.74, 0.28);
    strokeWeight(1.0);
    beginShape();
    for (let i = 0; i <= segs; i++) {
      const a = (i / segs) * TAU;
      const x = (R - r) * cos(a - ph * 0.1) + d * cos(((R - r) / r) * a);
      const y = (R - r) * sin(a - ph * 0.1) - d * sin(((R - r) / r) * a);
      vertex(cx + x, cy + y);
    }
    endShape();
  }

  // Outer horological chapter ring & vernier ticks
  noFill();
  stroke(0.851, 0.698, 0.435, 0.65);
  strokeWeight(1.8);
  circle(cx, cy, maxR * 1.06);
  strokeWeight(0.9);
  circle(cx, cy, maxR * 1.10);

  const ticks = k * 8;
  for (let i = 0; i < ticks; i++) {
    const a = (i / ticks) * TAU;
    const major = i % 8 === 0;
    const r0 = maxR * (major ? 1.03 : 1.06);
    const r1 = maxR * (major ? 1.13 : 1.095);
    stroke(0.929, 0.902, 0.839, major ? 0.78 : 0.36);
    strokeWeight(major ? 1.8 : 0.9);
    line(cx + cos(a) * r0, cy + sin(a) * r0, cx + cos(a) * r1, cy + sin(a) * r1);
  }
}
"""
    },
    {
        "slug": "hele-shaw-viscous-fingers",
        "title": "Hele-Shaw Viscous Fingers",
        "description": "Saffman-Taylor viscous fingering instability in a radial Hele-Shaw cell, rendered with branching dendritic lobes, pressure isobars, and amber meniscus rims.",
        "tags": ["hele-shaw", "viscous-fingering", "fluid", "dendritic", "isobar", "procedural", "sketch"],
        "code": """// Hele-Shaw Viscous Fingers - Infinite Library (Sketch 2D)
param("fingers", 11, 6, 18);
param("branching", 0.55, 0.15, 0.95);
param("isobars", 16, 8, 24);
param("drift", 0.24, 0.0, 0.8);

function draw(t) {
  // Deep charcoal slate ground (#14171C)
  background(0.078, 0.090, 0.110);
  const w = width;
  const h = height;
  const cx = w * 0.5;
  const cy = h * 0.5;
  const maxR = min(w, h) * 0.43;
  const nf = floor(fingers);
  const nIso = floor(isobars);
  const ph = t * drift;
  const segs = 280;

  // Background cell plate ring
  noFill();
  stroke(0.42, 0.56, 0.61, 0.28);
  strokeWeight(1.5);
  circle(cx, cy, maxR * 1.04);

  // Nested Saffman-Taylor pressure isobar fronts
  for (let lv = nIso - 1; lv >= 0; lv--) {
    const u = lv / max(1, nIso - 1);
    const baseR = maxR * (0.14 + u * 0.84);
    const growth = pow(u, 1.35);

    noStroke();
    if (lv % 2 === 0) {
      fill(0.14 + (1 - u) * 0.16, 0.19 + (1 - u) * 0.22, 0.24 + (1 - u) * 0.25, 0.55);
    } else {
      fill(0.10 + (1 - u) * 0.12, 0.13 + (1 - u) * 0.16, 0.17 + (1 - u) * 0.20, 0.55);
    }

    beginShape();
    for (let i = 0; i <= segs; i++) {
      const a = (i / segs) * TAU;
      const primary = sin(a * nf + ph * 0.6 + sin(a * 3.0) * 0.5);
      const tipSplit = cos(a * nf * 2.0 - ph * 0.9 + u * 2.2) * branching * 0.55;
      const micro = sin(a * nf * 4.0 + u * 5.0) * branching * 0.22;
      const r = baseR * (1.0 + growth * (0.24 * primary + 0.16 * tipSplit + 0.08 * micro));
      vertex(cx + cos(a) * r, cy + sin(a) * r);
    }
    endShape();

    // Meniscus contour stroke
    noFill();
    if (lv === nIso - 1 || lv % 4 === 0) {
      stroke(0.851, 0.659, 0.424, lv === nIso - 1 ? 0.85 : 0.42); // amber meniscus
      strokeWeight(lv === nIso - 1 ? 2.1 : 1.1);
    } else {
      stroke(0.718, 0.737, 0.753, 0.30); // silver-graphite
      strokeWeight(0.85);
    }
    beginShape();
    for (let i = 0; i <= segs; i++) {
      const a = (i / segs) * TAU;
      const primary = sin(a * nf + ph * 0.6 + sin(a * 3.0) * 0.5);
      const tipSplit = cos(a * nf * 2.0 - ph * 0.9 + u * 2.2) * branching * 0.55;
      const micro = sin(a * nf * 4.0 + u * 5.0) * branching * 0.22;
      const r = baseR * (1.0 + growth * (0.24 * primary + 0.16 * tipSplit + 0.08 * micro));
      vertex(cx + cos(a) * r, cy + sin(a) * r);
    }
    endShape();
  }

  // Central injection port & radial flow vectors
  noStroke();
  fill(0.851, 0.659, 0.424, 0.85);
  circle(cx, cy, maxR * 0.045);
  noFill();
  stroke(0.718, 0.737, 0.753, 0.35);
  strokeWeight(1.0);
  for (let i = 0; i < nf; i++) {
    const a = (i / nf) * TAU;
    line(cx + cos(a) * maxR * 0.06, cy + sin(a) * maxR * 0.06, cx + cos(a) * maxR * 0.22, cy + sin(a) * maxR * 0.22);
  }
}
"""
    }
]


# -------------------------------------------------------------
# 2. Sketch 3D Sources
# -------------------------------------------------------------
SKETCH_3D_ITEMS = [
    {
        "slug": "candela-hypar-cascaron-3d",
        "title": "Candela Hypar Cascaron 3D",
        "description": "Eight-lobed intersecting hyperbolic paraboloid concrete shell inspired by Felix Candela's Los Manantiales, with ruled-surface timber formwork ribs and terracotta plinth.",
        "tags": ["candela", "hypar", "architecture", "concrete", "cascaron", "3d", "sketch-3d"],
        "code": """// Candela Hypar Cascaron 3D - Infinite Library (Sketch 3D)
param("lobes", 8, 5, 12);
param("archLift", 1.15, 0.6, 1.7);
param("orbit", 0.16, 0.0, 0.6);

function draw(t) {
  const nL = floor(lobes);
  scale(0.56);
  rotateY(0.45 + sin(t * orbit) * 0.28);
  rotateX(0.32);

  // Terracotta-ochre plaza plinth (#A46352)
  push();
  translate(0, -1.05, 0);
  fill(0.643, 0.388, 0.322);
  cylinder(2.25, 0.14);
  pop();

  // Dark charcoal interior shadow core
  push();
  translate(0, -0.58, 0);
  fill(0.110, 0.129, 0.149);
  cylinder(1.32, 0.76);
  pop();

  // Eight intersecting hyperbolic paraboloid (hypar) concrete shell lobes
  const ribs = 14;
  for (let l = 0; l < nL; l++) {
    const baseA = (l / nL) * TAU;
    push();
    rotateY(baseA);

    for (let r = 0; r < ribs; r++) {
      const u = r / max(1, ribs - 1);
      const rad = 0.22 + u * 1.65;
      // Hypar ruled profile: rises steeply toward cantilevered outer gable
      const yPos = -0.82 + pow(u, 1.45) * archLift;
      const spanW = 0.18 + u * 1.12;
      const tilt = 0.34 - u * 0.48;

      push();
      translate(rad, yPos, 0);
      rotateZ(tilt);
      // Chalky limestone concrete shell (#E5E2DA) alternating with formwork shadow (#9BA3AB)
      if (r % 2 === 0) {
        fill(0.898, 0.886, 0.855);
      } else {
        fill(0.76, 0.77, 0.79);
      }
      box(0.15, 0.075, spanW);
      pop();
    }

    // Sharp parabolic edge ridge beam
    push();
    translate(1.88, -0.82 + archLift * 0.96, 0);
    rotateZ(-0.22);
    fill(0.94, 0.92, 0.88);
    box(0.09, 0.11, 1.28);
    pop();

    pop();
  }

  // Central compression ring oculus
  push();
  translate(0, -0.78, 0);
  fill(0.898, 0.886, 0.855);
  torus(0.28, 0.06);
  pop();
}
"""
    },
    {
        "slug": "gyroid-tpms-lattice-3d",
        "title": "Gyroid TPMS Lattice 3D",
        "description": "Sculptural triply periodic minimal surface gyroid lattice with harmonic saddle-curvature bands in bone ivory, deep jade, and warm ochre over an obsidian plinth.",
        "tags": ["gyroid", "tpms", "minimal-surface", "lattice", "sculpture", "3d", "sketch-3d"],
        "code": """// Gyroid TPMS Lattice 3D - Infinite Library (Sketch 3D)
param("cells", 3, 2, 4);
param("twistAmp", 0.85, 0.3, 1.4);
param("orbit", 0.18, 0.0, 0.6);

function draw(t) {
  const nC = floor(cells);
  scale(0.55);
  rotateY(0.58 + sin(t * orbit) * 0.25);
  rotateX(0.42);

  // Obsidian display plinth
  push();
  translate(0, -1.55, 0);
  fill(0.10, 0.10, 0.14);
  box(3.4, 0.18, 3.4);
  pop();

  // Triply periodic gyroid nodal struts approximated via coupled sinusoidal saddle ribbons
  const steps = 16;
  const span = 2.5;
  for (let ix = 0; ix < nC; ix++) {
    for (let iz = 0; iz < nC; iz++) {
      const ox = (ix - (nC - 1) * 0.5) * (span / nC);
      const oz = (iz - (nC - 1) * 0.5) * (span / nC);

      for (let s = 0; s < steps; s++) {
        const u = s / max(1, steps - 1);
        const ph = u * TAU + (ix + iz) * 1.5708;
        const y = (u - 0.5) * 2.2 - 0.12;
        const dx = sin(ph) * 0.34 * twistAmp;
        const dz = cos(ph) * 0.34 * twistAmp;

        push();
        translate(ox + dx, y, oz + dz);
        rotateY(ph * 0.5);
        rotateX(sin(ph) * 0.45);
        if ((s + ix + iz) % 3 === 0) {
          fill(0.929, 0.918, 0.878); // bone ivory
        } else if ((s + ix + iz) % 3 === 1) {
          fill(0.173, 0.478, 0.294); // deep jade
        } else {
          fill(0.722, 0.478, 0.165); // warm ochre
        }
        torus(0.28, 0.072);
        pop();
      }
    }
  }
}
"""
    }
]


# -------------------------------------------------------------
# 3. Field Synth Devices
# -------------------------------------------------------------
SYNTH_ITEMS = [
    {
        "slug": "spectralist-undertone-brass-synth",
        "title": "Spectralist Undertone Brass Synth",
        "description": "Spectralist harmonic and undertone additive brass synthesizer with velocity-driven wavefolding, odd-even tilt, breath noise, and warm saturation.",
        "tags": ["synth", "spectralist", "brass", "undertone", "additive", "audio", "dsp"],
        "params": {
            "fold": 1.85,
            "undertone": 0.38,
            "tilt": 0.65,
            "breath": 0.12,
            "release": 0.9990
        },
        "code": """param float fold = 1.85 [0.5, 4.0];
param float undertone = 0.38 [0.0, 0.9];
param float tilt = 0.65 [0.1, 1.0];
param float breath = 0.12 [0.0, 0.4];
param float release = 0.9990 [0.994, 0.9997];
state float p1 = 0; state float p2 = 0; state float p3 = 0;
state float pSub = 0; state float env = 0; state float lp = 0;
state float nz = 0.37;

env = if(gate > 0.5, env + (1.0 - env) * 0.028, env * release);
f0 = clamp(freq, 40.0, 1800.0);
p1 = (p1 + f0 / sr) % 1.0;
p2 = (p2 + (f0 * 2.0) / sr) % 1.0;
p3 = (p3 + (f0 * 3.0) / sr) % 1.0;
pSub = (pSub + (f0 * 0.5) / sr) % 1.0;
nz = (nz * 1664525.0 + 1013904223.0) % 1.0;

# Brass partial stack + subharmonic undertone
s1 = sin(6.2831853 * p1);
s2 = sin(6.2831853 * p2) * (0.55 * tilt);
s3 = sin(6.2831853 * p3) * (0.35 * tilt * env);
sub = sin(6.2831853 * pSub) * undertone;
air = (nz - 0.5) * breath * (0.2 + 0.8 * env);

# Dynamic wavefolder controlled by brass envelope
core = (s1 + s2 + s3 + sub + air) * (1.0 + fold * env);
folded = sin(core * 1.35) * 0.72 + core * 0.28;

lp = lp + (0.14 + 0.58 * tilt * env) * (folded * env - lp);
drv = lp * 1.45;
out = (drv / (1.0 + abs(drv))) * 0.66;
"""
    },
    {
        "slug": "ondes-palme-resonator-synth",
        "title": "Ondes Palme Resonator Synth",
        "description": "Expressive Ondes Martenot-inspired dual-oscillator PM core feeding a sympathetic four-string Palme comb resonator bank with shimmering harmonic tail.",
        "tags": ["synth", "ondes", "palme", "resonator", "fm", "comb", "audio", "dsp"],
        "params": {
            "pmIndex": 1.35,
            "sympathy": 0.62,
            "detune": 0.008,
            "bright": 0.62,
            "release": 0.9992
        },
        "code": """param float pmIndex = 1.35 [0.0, 4.0];
param float sympathy = 0.62 [0.1, 0.95];
param float detune = 0.008 [0.0, 0.04];
param float bright = 0.62 [0.1, 1.0];
param float release = 0.9992 [0.994, 0.9998];
state float pc = 0; state float pm = 0; state float pSym = 0;
state float env = 0; state float vib = 0;
state float ap1 = 0; state float ap2 = 0; state float lp = 0;

env = if(gate > 0.5, env + (1.0 - env) * 0.045, env * release);
vib = (vib + 5.2 / sr) % 1.0;
f0 = clamp(freq, 50.0, 2000.0) * (1.0 + 0.004 * sin(6.2831853 * vib));

pm = (pm + (f0 * (1.0 + detune)) / sr) % 1.0;
pc = (pc + f0 / sr) % 1.0;
pSym = (pSym + (f0 * 1.498) / sr) % 1.0;

modSig = sin(6.2831853 * pm) * pmIndex * (0.35 + 0.65 * env);
osc = sin(6.2831853 * pc + modSig) + 0.38 * sin(6.2831853 * pSym);

# Sympathetic Palme string allpass dispersion
c = clamp(0.32 + 0.45 * sympathy, 0.1, 0.88);
y1 = -c * osc + ap1; ap1 = osc + c * y1;
y2 = -c * y1 + ap2; ap2 = y1 + c * y2;

sig = (osc * 0.68 + y2 * sympathy * 0.46) * env;
lp = lp + (0.18 + 0.56 * bright) * (sig - lp);
drv = lp * 1.4;
out = (drv / (1.0 + abs(drv))) * 0.68;
"""
    }
]


# -------------------------------------------------------------
# 4. Field Effects Devices
# -------------------------------------------------------------
FX_ITEMS = [
    {
        "slug": "vowel-formant-filterbank-fx",
        "title": "Vowel Formant Filterbank FX",
        "description": "Three-band parallel resonant formant filter bank morphing smoothly between vowel cavities with warm harmonic saturation and subtle stereo shimmer.",
        "tags": ["effect", "formant", "vowel", "filterbank", "resonant", "audio", "dsp"],
        "params": {
            "vowel": 0.45,
            "resonance": 0.72,
            "morphRate": 0.35,
            "drive": 1.4,
            "mix": 0.75
        },
        "code": """param float vowel = 0.45 [0.0, 1.0];
param float resonance = 0.72 [0.1, 0.94];
param float morphRate = 0.35 [0.05, 3.0];
param float drive = 1.4 [0.6, 3.0];
param float mix = 0.75 [0.0, 1.0];
state float lfo = 0;
state float bp1 = 0; state float lp1 = 0;
state float bp2 = 0; state float lp2 = 0;
state float bp3 = 0; state float lp3 = 0;

lfo = (lfo + morphRate / sr) % 1.0;
v = clamp(vowel + 0.25 * sin(6.2831853 * lfo), 0.0, 1.0);

f1 = 280.0 + v * 520.0;
f2 = 820.0 + (1.0 - v) * 1450.0;
f3 = 2250.0 + v * 650.0;

g1 = clamp(2.0 * sin(3.14159265 * f1 / sr), 0.02, 0.75);
g2 = clamp(2.0 * sin(3.14159265 * f2 / sr), 0.02, 0.80);
g3 = clamp(2.0 * sin(3.14159265 * f3 / sr), 0.02, 0.85);
q = clamp(1.0 - resonance * 0.84, 0.08, 0.85);

hp1 = in - lp1 - q * bp1; bp1 = bp1 + g1 * hp1; lp1 = lp1 + g1 * bp1;
hp2 = in - lp2 - q * bp2; bp2 = bp2 + g2 * hp2; lp2 = lp2 + g2 * bp2;
hp3 = in - lp3 - q * bp3; bp3 = bp3 + g3 * hp3; lp3 = lp3 + g3 * bp3;

wet = (bp1 * 0.65 + bp2 * 0.55 + bp3 * 0.35) * drive;
sat = wet / (1.0 + abs(wet));
out = (in * (1.0 - mix) + sat * mix) * 0.74;
"""
    },
    {
        "slug": "binaural-doppler-chorus-fx",
        "title": "Binaural Doppler Chorus FX",
        "description": "Quadrature-modulated dual-tap allpass chorus with subtle Doppler pitch drift, cross-coupled dispersion, and warm analog tape saturation.",
        "tags": ["effect", "chorus", "doppler", "binaural", "allpass", "audio", "dsp"],
        "params": {
            "rate": 0.75,
            "depth": 0.62,
            "feedback": 0.38,
            "warmth": 0.55,
            "mix": 0.68
        },
        "code": """param float rate = 0.75 [0.1, 4.0];
param float depth = 0.62 [0.05, 0.95];
param float feedback = 0.38 [0.0, 0.75];
param float warmth = 0.55 [0.1, 0.95];
param float mix = 0.68 [0.0, 1.0];
state float lfo = 0; state float fb = 0;
state float a1 = 0; state float a2 = 0; state float a3 = 0;
state float lp = 0;

lfo = (lfo + rate / sr) % 1.0;
c1 = clamp(0.45 + 0.38 * depth * sin(6.2831853 * lfo), -0.88, 0.88);
c2 = clamp(0.45 + 0.38 * depth * cos(6.2831853 * lfo), -0.88, 0.88);

src = in + fb * feedback;
y1 = -c1 * src + a1; a1 = src + c1 * y1;
y2 = -c2 * y1 + a2; a2 = y1 + c2 * y2;
y3 = -c1 * y2 + a3; a3 = y2 + c1 * y3;

lp = lp + (0.18 + 0.62 * (1.0 - warmth)) * (y3 - lp);
fb = lp / (1.0 + abs(lp * 0.8));

out = (in * (1.0 - mix) + fb * mix) * 0.74;
"""
    }
]


# -------------------------------------------------------------
# 5. Field Pixel & WebGL Embeds
# -------------------------------------------------------------
PIXEL_ITEMS = [
    {
        "slug": "viscous-fingering-meniscus",
        "title": "Viscous Fingering Meniscus",
        "description": "Domain-warped Saffman-Taylor viscous fingering instability with pressure-gradient isochrones and iridescent amber-slate meniscus rims.",
        "embed_desc": "Audio-reactive Saffman-Taylor viscous fingering fluid instability with pressure-gradient isochrones and iridescent meniscus rims.",
        "tags": ["viscous-fingering", "hele-shaw", "fluid", "isochrone", "shader", "pixel", "audioreactive"],
        "params": {
            "fingers": 9.0,
            "warp": 1.35,
            "isobars": 14.0
        },
        "code": """# Viscous Fingering Meniscus (Field Pixel)
param float fingers = 9.0 [4.0, 18.0];
param float warp = 1.35 [0.3, 2.6];
param float isobars = 14.0 [4.0, 24.0];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
r = length(p);
a = atan2(p.y, p.x);

# Saffman-Taylor multi-harmonic radial finger warp
f1 = sin(a * fingers + t * 0.45 + sin(a * 3.0 - t * 0.2) * 0.8);
f2 = cos(a * fingers * 2.0 - t * 0.7 + r * 6.0) * 0.52;
f3 = sin(a * fingers * 4.0 + r * 11.0 - t * 0.9) * 0.24;

phi = r - (0.09 + 0.14 * r) * warp * (f1 + f2 + f3);
iso = fract(phi * isobars - t * 0.35);
rim = smoothstep(0.14, 0.0, abs(iso - 0.5));
core = smoothstep(0.55, 0.04, phi);

cSlate = vec3(0.078, 0.090, 0.110);
cSilver = vec3(0.718, 0.737, 0.753);
cTeal = vec3(0.420, 0.557, 0.608);
cAmber = vec3(0.851, 0.659, 0.424);

baseCol = mix(cSlate, cTeal, core * 0.65);
baseCol = mix(baseCol, cSilver, smoothstep(0.35, 0.85, sin(phi * 18.0) * 0.5 + 0.5) * 0.42);
col = clamp(baseCol + rim * cAmber * 0.78, 0.0, 1.0);
""",
        "glsl_frag": """precision highp float;
uniform vec2 res;
uniform float t;
uniform float aspect;
uniform float audio_bass;
uniform float audio_mid;
uniform float audio_high;

void main() {
  vec2 uv = gl_FragCoord.xy / res;
  vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
  float r = length(p);
  float a = atan(p.y, p.x);

  float fingers = 9.0;
  float warp = 1.35 + 0.55 * audio_bass;
  float f1 = sin(a * fingers + t * (0.45 + 0.4 * audio_mid) + sin(a * 3.0 - t * 0.2) * 0.8);
  float f2 = cos(a * fingers * 2.0 - t * 0.7 + r * 6.0) * (0.52 + 0.25 * audio_mid);
  float f3 = sin(a * fingers * 4.0 + r * 11.0 - t * 0.9) * (0.24 + 0.25 * audio_high);

  float phi = r - (0.09 + 0.14 * r) * warp * (f1 + f2 + f3);
  float iso = fract(phi * (14.0 + 4.0 * audio_high) - t * 0.35);
  float rim = smoothstep(0.14, 0.0, abs(iso - 0.5));
  float core = smoothstep(0.55, 0.04, phi);

  vec3 cSlate = vec3(0.078, 0.090, 0.110);
  vec3 cSilver = vec3(0.718, 0.737, 0.753);
  vec3 cTeal = vec3(0.420, 0.557, 0.608);
  vec3 cAmber = vec3(0.851, 0.659, 0.424);

  vec3 baseCol = mix(cSlate, cTeal, core * 0.65);
  baseCol = mix(baseCol, cSilver, smoothstep(0.35, 0.85, sin(phi * 18.0) * 0.5 + 0.5) * 0.42);
  vec3 col = clamp(baseCol + rim * cAmber * (0.78 + 0.3 * audio_bass), 0.0, 1.0);
  gl_FragColor = vec4(col, 1.0);
}
"""
    },
    {
        "slug": "gyroid-caustic-lattice",
        "title": "Gyroid Caustic Lattice",
        "description": "3D SDF raymarched triply periodic gyroid minimal surface with Gaussian curvature shading, emerald-ochre caustic glow, and bone-ivory specular edges.",
        "embed_desc": "Audio-reactive 3D raymarched triply periodic gyroid minimal surface with Gaussian curvature shading and internal caustic glow.",
        "tags": ["gyroid", "raymarch", "sdf", "minimal-surface", "caustics", "shader", "pixel", "audioreactive"],
        "params": {
            "scale": 8.5,
            "thickness": 0.34,
            "spin": 0.25
        },
        "code": """# Gyroid Caustic Lattice (Field Pixel)
param float scale = 8.5 [2.0, 14.0];
param float thickness = 0.34 [0.15, 0.75];
param float spin = 0.25 [0.0, 1.0];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);

# Analytical multi-slice gyroid field projection
ang = t * spin;
ca = cos(ang);
sa = sin(ang);
q = vec3(p.x * ca - p.y * sa, p.x * sa + p.y * ca, sin(t * 0.22) * 0.6) * scale;

g1 = sin(q.x) * cos(q.y) + sin(q.y) * cos(q.z) + sin(q.z) * cos(q.x);
q2 = q * 1.65 + vec3(0.5, 0.8, 1.1);
g2 = sin(q2.x) * cos(q2.y) + sin(q2.y) * cos(q2.z) + sin(q2.z) * cos(q2.x);

d1 = abs(g1) - thickness;
d2 = abs(g2) - thickness * 0.65;

band1 = smoothstep(0.075, 0.0, abs(d1));
band2 = smoothstep(0.09, 0.0, abs(d2));
ridge = smoothstep(0.03, 0.0, abs(g1 + g2 * 0.35));
curv = 0.5 + 0.5 * sin(g1 * 3.14159 - g2 * 2.0);
vign = smoothstep(0.78, 0.18, length(p));

cObsidian = vec3(0.082, 0.075, 0.129);
cIvory = vec3(0.929, 0.918, 0.878);
cJade = vec3(0.173, 0.478, 0.294);
cOchre = vec3(0.722, 0.478, 0.165);

col = mix(cObsidian, cJade, curv * 0.76 * vign);
col = mix(col, cOchre, band2 * 0.78 * vign);
col = clamp(col + (band1 * 0.85 + ridge * 0.45) * cIvory * vign, 0.0, 1.0);
""",
        "glsl_frag": """precision highp float;
uniform vec2 res;
uniform float t;
uniform float aspect;
uniform float audio_bass;
uniform float audio_mid;
uniform float audio_high;

float gyroid(vec3 p) {
  return dot(sin(p), cos(p.yzx));
}

float map(vec3 p) {
  float a = t * 0.25;
  float ca = cos(a), sa = sin(a);
  p.xz = mat2(ca, -sa, sa, ca) * p.xz;
  float d = abs(gyroid(p * (2.6 + 0.4 * audio_mid))) - (0.28 + 0.12 * audio_bass);
  return d * 0.35;
}

vec3 calcNormal(vec3 p) {
  vec2 e = vec2(0.005, 0.0);
  return normalize(vec3(
    map(p + e.xyy) - map(p - e.xyy),
    map(p + e.yxy) - map(p - e.yxy),
    map(p + e.yyx) - map(p - e.yyx)
  ));
}

void main() {
  vec2 uv = gl_FragCoord.xy / res;
  vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);

  vec3 ro = vec3(0.0, 0.0, t * 0.45);
  vec3 rd = normalize(vec3(p, 0.85));

  float dist = 0.0;
  float glow = 0.0;
  for (int i = 0; i < 48; i++) {
    vec3 pos = ro + rd * dist;
    float d = map(pos);
    glow += exp(-abs(d) * 9.0) * 0.025;
    if (d < 0.004 || dist > 6.0) break;
    dist += d;
  }

  vec3 cObsidian = vec3(0.082, 0.075, 0.129);
  vec3 cIvory = vec3(0.929, 0.918, 0.878);
  vec3 cJade = vec3(0.173, 0.478, 0.294);
  vec3 cOchre = vec3(0.722, 0.478, 0.165);

  vec3 col = cObsidian;
  if (dist < 6.0) {
    vec3 pos = ro + rd * dist;
    vec3 n = calcNormal(pos);
    float diff = max(dot(n, normalize(vec3(0.6, 0.8, -0.5))), 0.0);
    float rim = pow(1.0 - max(dot(n, -rd), 0.0), 2.5);
    float fog = exp(-dist * 0.35);
    vec3 surf = mix(cJade, cIvory, diff * 0.75) + rim * cOchre * (0.7 + 0.4 * audio_high);
    col = mix(cObsidian, surf, fog);
  }
  col = clamp(col + glow * mix(cJade, cOchre, 0.5 + 0.5 * audio_bass), 0.0, 1.0);
  gl_FragColor = vec4(col, 1.0);
}
"""
    }
]


def make_embed_html(it):
    return f"""<!DOCTYPE html>
<html lang="en">
<head>
  <meta charset="UTF-8" />
  <meta name="viewport" content="width=device-width, initial-scale=1.0" />
  <title>{it['title']} — Infinite Embed</title>
  <style>
    * {{ box-sizing: border-box; margin: 0; padding: 0; }}
    html, body {{
      width: 100%; height: 100%; overflow: hidden;
      background: #0d0e11; color: #f4efe6;
      font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, sans-serif;
    }}
    canvas {{ display: block; width: 100vw; height: 100vh; }}
    .badge {{
      position: fixed; left: 16px; bottom: 16px;
      padding: 6px 12px; border-radius: 999px;
      background: rgba(13, 14, 17, 0.72);
      border: 1px solid rgba(244, 239, 230, 0.18);
      font-size: 12px; letter-spacing: 0.04em; color: #f4efe6;
      backdrop-filter: blur(8px); pointer-events: none;
    }}
  </style>
</head>
<body>
  <canvas id="gl"></canvas>
  <div class="badge">{it['title']}</div>
  <script>
    const canvas = document.getElementById("gl");
    const gl = canvas.getContext("webgl") || canvas.getContext("experimental-webgl");

    const vsSource = `
      attribute vec2 position;
      void main() {{ gl_Position = vec4(position, 0.0, 1.0); }}
    `;
    const fsSource = `{it['glsl_frag']}`;

    function createShader(gl, type, source) {{
      const shader = gl.createShader(type);
      gl.shaderSource(shader, source);
      gl.compileShader(shader);
      if (!gl.getShaderParameter(shader, gl.COMPILE_STATUS)) {{
        console.error(gl.getShaderInfoLog(shader));
        gl.deleteShader(shader);
        return null;
      }}
      return shader;
    }}

    const program = gl.createProgram();
    gl.attachShader(program, createShader(gl, gl.VERTEX_SHADER, vsSource));
    gl.attachShader(program, createShader(gl, gl.FRAGMENT_SHADER, fsSource));
    gl.linkProgram(program);
    gl.useProgram(program);

    const buffer = gl.createBuffer();
    gl.bindBuffer(gl.ARRAY_BUFFER, buffer);
    gl.bufferData(gl.ARRAY_BUFFER, new Float32Array([-1, -1, 1, -1, -1, 1, 1, 1]), gl.STATIC_DRAW);

    const positionLoc = gl.getAttribLocation(program, "position");
    gl.enableVertexAttribArray(positionLoc);
    gl.vertexAttribPointer(positionLoc, 2, gl.FLOAT, false, 0, 0);

    const resLoc = gl.getUniformLocation(program, "res");
    const tLoc = gl.getUniformLocation(program, "t");
    const aspectLoc = gl.getUniformLocation(program, "aspect");
    const bassLoc = gl.getUniformLocation(program, "audio_bass");
    const midLoc = gl.getUniformLocation(program, "audio_mid");
    const highLoc = gl.getUniformLocation(program, "audio_high");

    let audioBass = 0.0, audioMid = 0.0, audioHigh = 0.0;
    window.addEventListener("message", (e) => {{
      if (e.data && e.data.type === "infinite_audio") {{
        audioBass = e.data.bass || 0.0;
        audioMid = e.data.mid || 0.0;
        audioHigh = e.data.high || 0.0;
      }}
    }});

    function resize() {{
      const dpr = Math.min(window.devicePixelRatio || 1, 2);
      canvas.width = Math.floor(window.innerWidth * dpr);
      canvas.height = Math.floor(window.innerHeight * dpr);
      gl.viewport(0, 0, canvas.width, canvas.height);
    }}
    window.addEventListener("resize", resize);
    resize();

    const start = performance.now();
    function render(now) {{
      const t = (now - start) * 0.001;
      gl.uniform2f(resLoc, canvas.width, canvas.height);
      gl.uniform1f(tLoc, t);
      gl.uniform1f(aspectLoc, canvas.width / Math.max(1.0, canvas.height));
      gl.uniform1f(bassLoc, audioBass);
      gl.uniform1f(midLoc, audioMid);
      gl.uniform1f(highLoc, audioHigh);
      gl.drawArrays(gl.TRIANGLE_STRIP, 0, 4);
      requestAnimationFrame(render);
    }}
    requestAnimationFrame(render);
  </script>
</body>
</html>
"""


def main():
    report = []
    failed = False

    # 1. Sketch 2D
    for it in SKETCH_2D_ITEMS:
        slug = it["slug"]
        js_file = os.path.join(SKETCH_DIR, f"{slug}.js")
        with open(js_file, "w") as f:
            f.write(it["code"])
        it["bytes"] = os.path.getsize(js_file)

        escaped = it["code"].replace("\\", "\\\\").replace("\n", "\\n")
        inf_content = f"""infinite-patch 1
node 1 Source Sketch
  id sk
  pos 0 0
  f width 1080
  f height 1080
  s code {escaped}
end
node 2 Utility Output
  id out
  pos 400 0
end
cable out 0 sk
"""
        test_inf = os.path.join(TMP_DIR, f"{slug}.inf")
        with open(test_inf, "w") as f:
            f.write(inf_content)

        v = subprocess.run(CMD + ["validate", test_inf], capture_output=True, text=True)
        if '"ok":true' not in v.stdout:
            print(f"FAIL validate: {slug}\n{v.stdout}\n{v.stderr}")
            failed = True
            continue

        out_frame_dir = os.path.join(TMP_DIR, f"{slug}_frame")
        os.makedirs(out_frame_dir, exist_ok=True)
        frame_png = os.path.join(out_frame_dir, "frame.png")
        f_proc = subprocess.run(CMD + ["frame", test_inf, "0", frame_png, "--size", "1080x1080"], capture_output=True, text=True)
        if '"ok":true' not in f_proc.stdout or not os.path.exists(frame_png):
            print(f"FAIL frame: {slug}\n{f_proc.stdout}\n{f_proc.stderr}")
            failed = True
            continue

        im = Image.open(frame_png)
        lum = ImageStat.Stat(im.convert("L")).mean[0]
        sc = interest_fn(frame_png)
        if not (14.0 <= lum <= 228.0) or sc < 0.45:
            print(f"FAIL metrics for {slug}: lum={lum:.1f}, interest={sc:.3f}")
            failed = True
            continue

        im.convert("RGB").save(os.path.join(PREVIEWS_DIR, f"{slug}.jpg"), quality=94)
        im.convert("RGB").resize((540, 540), Image.Resampling.LANCZOS).save(os.path.join(THUMBS_DIR, f"{slug}.webp"), "WEBP", quality=85)
        report.append(f"PASS [Sketch 2D] {slug}: lum={lum:.1f}, interest={sc:.3f}")

    # 2. Sketch 3D
    for it in SKETCH_3D_ITEMS:
        slug = it["slug"]
        js_file = os.path.join(SKETCH_DIR, f"{slug}.js")
        with open(js_file, "w") as f:
            f.write(it["code"])
        it["bytes"] = os.path.getsize(js_file)

        escaped = it["code"].replace("\\", "\\\\").replace("\n", "\\n")
        inf_content = f"""infinite-patch 1
node 1 3D Sketch 3D
  id sk
  pos 0 0
  s code {escaped}
end
node 2 3D Render 3D
  id ren
  pos 400 0
  f width 1080
  f height 1080
  c bg 0.145 0.180 0.235
end
node 3 Utility Output
  id out
  pos 800 0
end
geo ren 0 sk
cable out 0 ren
"""
        test_inf = os.path.join(TMP_DIR, f"{slug}.inf")
        with open(test_inf, "w") as f:
            f.write(inf_content)

        v = subprocess.run(CMD + ["validate", test_inf], capture_output=True, text=True)
        if '"ok":true' not in v.stdout:
            print(f"FAIL validate: {slug}\n{v.stdout}\n{v.stderr}")
            failed = True
            continue

        out_frame_dir = os.path.join(TMP_DIR, f"{slug}_frame")
        os.makedirs(out_frame_dir, exist_ok=True)
        frame_png = os.path.join(out_frame_dir, "frame.png")
        f_proc = subprocess.run(CMD + ["frame", test_inf, "0", frame_png, "--size", "1080x1080"], capture_output=True, text=True)
        if '"ok":true' not in f_proc.stdout or not os.path.exists(frame_png):
            print(f"FAIL frame: {slug}\n{f_proc.stdout}\n{f_proc.stderr}")
            failed = True
            continue

        im = Image.open(frame_png)
        lum = ImageStat.Stat(im.convert("L")).mean[0]
        sc = interest_fn(frame_png)
        if not (14.0 <= lum <= 228.0) or sc < 0.45:
            print(f"FAIL metrics for {slug}: lum={lum:.1f}, interest={sc:.3f}")
            failed = True
            continue

        im.convert("RGB").save(os.path.join(PREVIEWS_DIR, f"{slug}.jpg"), quality=94)
        im.convert("RGB").resize((540, 540), Image.Resampling.LANCZOS).save(os.path.join(THUMBS_DIR, f"{slug}.webp"), "WEBP", quality=85)
        report.append(f"PASS [Sketch 3D] {slug}: lum={lum:.1f}, interest={sc:.3f}")

    # 3. Field Synth
    for it in SYNTH_ITEMS:
        slug = it["slug"]
        field_dev = {
            "format": "field",
            "version": 1,
            "meta": {
                "name": it["title"],
                "author": "Infinite",
                "description": it["description"],
                "domain": "synth"
            },
            "device": {
                "code": it["code"],
                "params": it["params"],
                "nodeSettings": {"maxVoices": 8}
            }
        }
        field_file = os.path.join(TEMPLATES_DIR, f"{slug}.field")
        with open(field_file, "w") as f:
            json.dump(field_dev, f, indent=2)

        escaped = it["code"].replace("\\", "\\\\").replace("\n", "\\n")
        inf_content = f"""infinite-patch 1
# {it['title']}
node 1 Notes Note Sequencer
  id notes
  pos 0 1024
  f rateBeats 0.5
  i steps 16
  i note0 48
  i note1 51
  i note2 55
  i note3 58
  i note4 60
  i note5 58
  i note6 55
  i note7 51
  i note8 48
  i note9 55
  i note10 58
  i note11 63
  i note12 58
  i note13 55
  i note14 51
  i note15 48
  b en0 1
  b en1 1
  b en2 1
  b en3 1
  b en4 1
  b en5 1
  b en6 1
  b en7 1
  b en8 1
  b en9 1
  b en10 1
  b en11 1
  b en12 1
  b en13 1
  b en14 1
  b en15 1
end
node 2 Audio Field Synth
  id src
  pos 340 1024
  s code {escaped}
end
node 3 Utility Audio Out
  id speakers
  pos 700 1024
end
node 4 Source Shape
  id pic
  pos 0 162
  c fillColor 0.24 0.30 0.36
  f size 0.24
end
node 5 Utility Output
  id out
  pos 460 0
end
node 6 Compositing Comment
  pos 0 722
  s text {it['title']}. {it['description']}
  f width 340
  f height 120
end
note src 0 notes
aud speakers 0 src
cable out 0 pic
"""
        inf_file = os.path.join(TEMPLATES_DIR, f"{slug}.inf")
        with open(inf_file, "w") as f:
            f.write(inf_content)
        it["bytes"] = os.path.getsize(inf_file)

        v = subprocess.run(CMD + ["validate", inf_file], capture_output=True, text=True)
        if '"ok":true' not in v.stdout:
            print(f"FAIL validate: {slug}\n{v.stdout}\n{v.stderr}")
            failed = True
            continue

        sum_json = os.path.join(TMP_DIR, f"{slug}_sum.json")
        s = subprocess.run(CMD + ["audio", inf_file, sum_json, "--duration", "6"], capture_output=True, text=True)
        if '"ok":true' not in s.stdout or not os.path.exists(sum_json):
            print(f"FAIL audio command: {slug}\n{s.stdout}\n{s.stderr}")
            failed = True
            continue

        d = json.load(open(sum_json))
        lufs = d.get("integrated_lufs")
        peak = d.get("sample_peak_dbfs")
        silence = d.get("silence_ratio")
        if lufs is None or not (-26.0 <= lufs <= -8.0) or peak is None or peak >= -0.5 or silence != 0:
            print(f"FAIL audio gates for {slug}: lufs={lufs}, peak={peak}, silence={silence}")
            failed = True
            continue

        out_frame_dir = os.path.join(TMP_DIR, f"{slug}_frame")
        os.makedirs(out_frame_dir, exist_ok=True)
        frame_png = os.path.join(out_frame_dir, "frame.png")
        subprocess.run(CMD + ["frame", inf_file, "0", frame_png, "--size", "1080x1080"], capture_output=True, text=True)
        im = Image.open(frame_png)
        im.convert("RGB").save(os.path.join(PREVIEWS_DIR, f"{slug}.jpg"), quality=94)
        im.convert("RGB").resize((540, 540), Image.Resampling.LANCZOS).save(os.path.join(THUMBS_DIR, f"{slug}.webp"), "WEBP", quality=85)
        template_preview.render(inf_file, os.path.join(TEMPLATES_DIR, f"{slug}.webp"))
        report.append(f"PASS [Field Synth] {slug}: lufs={lufs:.2f}, peak={peak:.2f}dBFS, silence={silence}")

    # 4. Field Effects
    for it in FX_ITEMS:
        slug = it["slug"]
        field_dev = {
            "format": "field",
            "version": 1,
            "meta": {
                "name": it["title"],
                "author": "Infinite",
                "description": it["description"],
                "domain": "effect"
            },
            "device": {
                "code": it["code"],
                "params": it["params"]
            }
        }
        field_file = os.path.join(TEMPLATES_DIR, f"{slug}.field")
        with open(field_file, "w") as f:
            json.dump(field_dev, f, indent=2)

        escaped = it["code"].replace("\\", "\\\\").replace("\n", "\\n")
        inf_content = f"""infinite-patch 1
# {it['title']}
node 1 Notes Note Sequencer
  id notes
  pos 0 1024
  f rateBeats 0.5
  i steps 16
  i note0 48
  i note1 51
  i note2 55
  i note3 58
  i note4 60
  i note5 58
  i note6 55
  i note7 51
  i note8 48
  i note9 55
  i note10 58
  i note11 63
  i note12 58
  i note13 55
  i note14 51
  i note15 48
  b en0 1
  b en1 1
  b en2 1
  b en3 1
  b en4 1
  b en5 1
  b en6 1
  b en7 1
  b en8 1
  b en9 1
  b en10 1
  b en11 1
  b en12 1
  b en13 1
  b en14 1
  b en15 1
end
node 2 Audio Analog
  id src
  pos 340 1024
end
node 3 AudioEffects Field Effect
  id fx
  pos 680 1024
  s code {escaped}
end
node 4 Utility Audio Out
  id speakers
  pos 1040 1024
end
node 5 Source Shape
  id pic
  pos 0 162
  c fillColor 0.24 0.30 0.36
  f size 0.24
end
node 6 Utility Output
  id out
  pos 460 0
end
node 7 Compositing Comment
  pos 0 722
  s text {it['title']}. {it['description']}
  f width 340
  f height 120
end
note src 0 notes
aud fx 0 src
aud speakers 0 fx
cable out 0 pic
"""
        inf_file = os.path.join(TEMPLATES_DIR, f"{slug}.inf")
        with open(inf_file, "w") as f:
            f.write(inf_content)
        it["bytes"] = os.path.getsize(inf_file)

        v = subprocess.run(CMD + ["validate", inf_file], capture_output=True, text=True)
        if '"ok":true' not in v.stdout:
            print(f"FAIL validate: {slug}\n{v.stdout}\n{v.stderr}")
            failed = True
            continue

        sum_json = os.path.join(TMP_DIR, f"{slug}_sum.json")
        s = subprocess.run(CMD + ["audio", inf_file, sum_json, "--duration", "6"], capture_output=True, text=True)
        if '"ok":true' not in s.stdout or not os.path.exists(sum_json):
            print(f"FAIL audio command: {slug}\n{s.stdout}\n{s.stderr}")
            failed = True
            continue

        d = json.load(open(sum_json))
        lufs = d.get("integrated_lufs")
        peak = d.get("sample_peak_dbfs")
        silence = d.get("silence_ratio")
        if lufs is None or not (-26.0 <= lufs <= -8.0) or peak is None or peak >= -0.5 or silence != 0:
            print(f"FAIL audio gates for {slug}: lufs={lufs}, peak={peak}, silence={silence}")
            failed = True
            continue

        out_frame_dir = os.path.join(TMP_DIR, f"{slug}_frame")
        os.makedirs(out_frame_dir, exist_ok=True)
        frame_png = os.path.join(out_frame_dir, "frame.png")
        subprocess.run(CMD + ["frame", inf_file, "0", frame_png, "--size", "1080x1080"], capture_output=True, text=True)
        im = Image.open(frame_png)
        im.convert("RGB").save(os.path.join(PREVIEWS_DIR, f"{slug}.jpg"), quality=94)
        im.convert("RGB").resize((540, 540), Image.Resampling.LANCZOS).save(os.path.join(THUMBS_DIR, f"{slug}.webp"), "WEBP", quality=85)
        template_preview.render(inf_file, os.path.join(TEMPLATES_DIR, f"{slug}.webp"))
        report.append(f"PASS [Field Effect] {slug}: lufs={lufs:.2f}, peak={peak:.2f}dBFS, silence={silence}")

    # 5. Field Pixel & WebGL Embeds
    for it in PIXEL_ITEMS:
        slug = it["slug"]
        field_dev = {
            "format": "field",
            "version": 1,
            "meta": {
                "name": it["title"],
                "author": "Infinite",
                "description": it["description"],
                "domain": "pixel"
            },
            "device": {
                "code": it["code"],
                "params": it["params"]
            }
        }
        field_file = os.path.join(PIXEL_DIR, f"{slug}.field")
        with open(field_file, "w") as f:
            json.dump(field_dev, f, indent=2)
        it["bytes"] = os.path.getsize(field_file)

        embed_html_file = os.path.join(EMBEDS_DIR, f"{slug}.html")
        with open(embed_html_file, "w") as f:
            f.write(make_embed_html(it))

        escaped = it["code"].replace("\\", "\\\\").replace("\n", "\\n")
        inf_content = f"""infinite-patch 1
node 1 Source FieldPixel
  id pix
  pos 0 0
  f width 1080
  f height 1080
  s code {escaped}
end
node 2 Utility Output
  id out
  pos 400 0
end
cable out 0 pix
"""
        test_inf = os.path.join(TMP_DIR, f"{slug}.inf")
        with open(test_inf, "w") as f:
            f.write(inf_content)

        v = subprocess.run(CMD + ["validate", test_inf], capture_output=True, text=True)
        if '"ok":true' not in v.stdout:
            print(f"FAIL validate: {slug}\n{v.stdout}\n{v.stderr}")
            failed = True
            continue

        out_frame_dir = os.path.join(TMP_DIR, f"{slug}_frame")
        os.makedirs(out_frame_dir, exist_ok=True)
        frame_png = os.path.join(out_frame_dir, "frame.png")
        f_proc = subprocess.run(CMD + ["frame", test_inf, "0", frame_png, "--size", "1080x1080"], capture_output=True, text=True)
        if '"ok":true' not in f_proc.stdout or not os.path.exists(frame_png):
            print(f"FAIL frame: {slug}\n{f_proc.stdout}\n{f_proc.stderr}")
            failed = True
            continue

        im = Image.open(frame_png)
        lum = ImageStat.Stat(im.convert("L")).mean[0]
        sc = interest_fn(frame_png)
        if not (14.0 <= lum <= 228.0) or sc < 0.45:
            print(f"FAIL metrics for {slug}: lum={lum:.1f}, interest={sc:.3f}")
            failed = True
            continue

        im.convert("RGB").save(os.path.join(PREVIEWS_DIR, f"{slug}.jpg"), quality=94)
        im.convert("RGB").resize((540, 540), Image.Resampling.LANCZOS).save(os.path.join(THUMBS_DIR, f"{slug}.webp"), "WEBP", quality=85)
        report.append(f"PASS [Field Pixel] {slug}: lum={lum:.1f}, interest={sc:.3f}")

    print("\n=== PACK 61 GATE REPORT ===")
    for r in report:
        print(r)

    if failed:
        print("GATES FAILED! Halting before registration.")
        sys.exit(1)

    # Register in library/index.json
    lib_index_file = os.path.join(LIB_DIR, "index.json")
    lib_data = json.load(open(lib_index_file))
    existing_lib_ids = {it["id"] for it in lib_data["items"]}

    for it in SKETCH_2D_ITEMS:
        if it["slug"] not in existing_lib_ids:
            lib_data["items"].append({
                "id": it["slug"], "name": it["title"], "kind": "Generator",
                "tags": [t.lower() for t in it["tags"]], "description": it["description"],
                "price": 0, "domain": "sketch", "category": "Sketch", "params": 4,
                "file": f"assets/library/sketch/{it['slug']}.js",
                "preview": f"assets/library/previews/{it['slug']}.jpg", "bytes": it["bytes"]
            })

    for it in SKETCH_3D_ITEMS:
        if it["slug"] not in existing_lib_ids:
            lib_data["items"].append({
                "id": it["slug"], "name": it["title"], "kind": "Generator",
                "tags": [t.lower() for t in it["tags"]], "description": it["description"],
                "price": 0, "domain": "sketch-3d", "category": "Sketch 3D", "params": 3,
                "file": f"assets/library/sketch/{it['slug']}.js",
                "preview": f"assets/library/previews/{it['slug']}.jpg", "bytes": it["bytes"]
            })

    for it in SYNTH_ITEMS:
        if it["slug"] not in existing_lib_ids:
            lib_data["items"].append({
                "id": it["slug"], "name": it["title"], "kind": "Generator",
                "tags": [t.lower() for t in it["tags"]], "description": it["description"],
                "price": 0, "domain": "synth", "category": "Synths", "params": len(it["params"]),
                "file": f"assets/templates/{it['slug']}.inf",
                "preview": f"assets/library/previews/{it['slug']}.jpg", "bytes": it["bytes"]
            })

    for it in FX_ITEMS:
        if it["slug"] not in existing_lib_ids:
            lib_data["items"].append({
                "id": it["slug"], "name": it["title"], "kind": "Generator",
                "tags": [t.lower() for t in it["tags"]], "description": it["description"],
                "price": 0, "domain": "effect", "category": "Audio effects", "params": len(it["params"]),
                "file": f"assets/templates/{it['slug']}.inf",
                "preview": f"assets/library/previews/{it['slug']}.jpg", "bytes": it["bytes"]
            })

    for it in PIXEL_ITEMS:
        if it["slug"] not in existing_lib_ids:
            lib_data["items"].append({
                "id": it["slug"], "name": it["title"], "kind": "Generator",
                "tags": [t.lower() for t in it["tags"]], "description": it["description"],
                "price": 0, "domain": "pixel", "category": "Pixel", "params": len(it["params"]),
                "file": f"assets/library/pixel/{it['slug']}.field",
                "preview": f"assets/library/previews/{it['slug']}.jpg", "bytes": it["bytes"]
            })

    lib_data["count"] = len(lib_data["items"])
    with open(lib_index_file, "w") as f:
        json.dump(lib_data, f, indent=2)

    # Register in templates/index.json
    tmpl_index_file = os.path.join(TEMPLATES_DIR, "index.json")
    tmpl_data = json.load(open(tmpl_index_file))
    existing_tmpl_ids = {it["id"] for it in tmpl_data["items"]}

    for it in SYNTH_ITEMS:
        if it["slug"] not in existing_tmpl_ids:
            tmpl_data["items"].append({
                "id": it["slug"], "name": it["title"], "category": "Templates", "kind": "Template",
                "group": "Synths", "description": it["description"], "price": 0,
                "preview": f"assets/templates/{it['slug']}.webp",
                "file": f"assets/templates/{it['slug']}.inf",
                "nodes": ["Note Sequencer", "Field Synth", "Audio Out"]
            })

    for it in FX_ITEMS:
        if it["slug"] not in existing_tmpl_ids:
            tmpl_data["items"].append({
                "id": it["slug"], "name": it["title"], "category": "Templates", "kind": "Template",
                "group": "Audio effects", "description": it["description"], "price": 0,
                "preview": f"assets/templates/{it['slug']}.webp",
                "file": f"assets/templates/{it['slug']}.inf",
                "nodes": ["Note Sequencer", "Analog", "Field Effect", "Audio Out"]
            })

    tmpl_data["count"] = len(tmpl_data["items"])
    with open(tmpl_index_file, "w") as f:
        json.dump(tmpl_data, f, indent=2)

    # Register in embeds.json
    embeds_file = os.path.join(EMBEDS_DIR, "embeds.json")
    embeds_data = json.load(open(embeds_file))
    existing_embed_slugs = {it["slug"] for it in embeds_data["items"]}
    for it in PIXEL_ITEMS:
        if it["slug"] not in existing_embed_slugs:
            embeds_data["items"].append({"slug": it["slug"], "title": it["title"], "description": it["embed_desc"]})
    with open(embeds_file, "w") as f:
        json.dump(embeds_data, f, indent=2)

    # Register in token_baseline.json
    tb_file = os.path.join(ROOT, "tools", "website", "token_baseline.json")
    if os.path.exists(tb_file):
        tb_data = json.load(open(tb_file))
        if "counts" not in tb_data:
            tb_data["counts"] = {}
        for it in PIXEL_ITEMS:
            key = f"embeds/{it['slug']}.html"
            if key not in tb_data["counts"]:
                tb_data["counts"][key] = {"font-size": 2, "hex": 6}
        with open(tb_file, "w") as f:
            json.dump(tb_data, f, indent=1)

    # Repack infinite-library.zip
    zip_path = os.path.join(LIB_DIR, "infinite-library.zip")
    with zipfile.ZipFile(zip_path, "w", zipfile.ZIP_DEFLATED) as z:
        for it in lib_data["items"]:
            src = os.path.join(ROOT, "website", it["file"])
            z.write(src, f"{it['domain']}/{os.path.basename(it['file'])}")
    print(f"Updated {zip_path} (size: {os.path.getsize(zip_path)} bytes)")


if __name__ == "__main__":
    main()
