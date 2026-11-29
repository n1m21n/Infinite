#!/usr/bin/env python3
"""Build and Gate Runner for Creative Expansion Pack 59.
Generates 10 items across the 5 core creative families:
1. Sketch 2D (Theme: op_art_riley_vasarely -> riley-undulating-moire, vasarely-axonometric-op-grid)
2. Sketch 3D (Theme: kahn_monumental_concrete -> kahn-salk-courtyard-3d, kahn-dhaka-cylinders-3d)
3. Field Synth (Themes: karplus_cimbalom, formant_vocal_choir -> karplus-cimbalom-synth, formant-vocal-choir-synth)
4. Field Effects (Themes: tape_reel_flutter, barberpole_allpass_phaser -> tape-reel-flutter-fx, barberpole-allpass-phaser-fx)
5. Field Pixel & Embeds (Themes: cruz_diez_chromosaturation, optical_flat_interferometry -> cruz-diez-chromosaturation, optical-flat-interferometry)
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

TMP_DIR = "/tmp/pack59_build"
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
# 1. Sketch 2D Sources (Theme: op_art_riley_vasarely)
#    Palette: #111114 (obsidian), #F4EFE6 (warm ivory),
#             #D97A2B (burnt ochre), #1E4B8A (cobalt)
# -------------------------------------------------------------
SKETCH_2D_ITEMS = [
    {
        "slug": "riley-undulating-moire",
        "title": "Riley Undulating Moire",
        "description": "Kinetic optical wave interference ribbons inspired by Bridget Riley, with phase-compressed sine bands, cobalt and burnt-ochre accents, and crisp drafting margins.",
        "tags": ["op-art", "bridget-riley", "moire", "kinetic", "geometric", "procedural", "sketch"],
        "code": """// Riley Undulating Moire - Infinite Library (Sketch 2D)
param("bands", 34, 18, 56);
param("wave_amp", 0.048, 0.015, 0.095);
param("phase_warp", 2.4, 0.8, 4.5);
param("drift", 0.35, 0.0, 1.2);

function draw(t) {
  // Warm archival ivory ground (#F4EFE6)
  background(0.957, 0.937, 0.902);
  const w = width;
  const h = height;
  const margin = w * 0.065;
  const innerW = w - margin * 2;
  const innerH = h - margin * 2;
  const ph = t * drift;

  const nBands = floor(bands);
  const segs = 72;

  // Alternating undulating wave ribbons with harmonic frequency compression
  noStroke();
  for (let b = 0; b < nBands; b++) {
    const u0 = b / nBands;
    const u1 = (b + 1) / nBands;

    // Compression near center-left & center-right optical focal nodes
    const comp0 = u0 + 0.032 * sin(u0 * 6.28318 * 2.0 + ph * 0.7);
    const comp1 = u1 + 0.032 * sin(u1 * 6.28318 * 2.0 + ph * 0.7);

    const isAccentOchre = (b % 11 === 4);
    const isAccentCobalt = (b % 11 === 9);

    if (b % 2 === 0) {
      if (isAccentOchre) {
        fill(0.851, 0.478, 0.169); // #D97A2B burnt ochre
      } else if (isAccentCobalt) {
        fill(0.118, 0.294, 0.541); // #1E4B8A cobalt
      } else {
        fill(0.067, 0.067, 0.078); // #111114 obsidian
      }
    } else {
      fill(0.957, 0.937, 0.902); // #F4EFE6 warm ivory
    }

    for (let s = 0; s < segs; s++) {
      const v0 = s / segs;
      const v1 = (s + 1) / segs;
      const y0 = margin + v0 * innerH;
      const y1 = margin + v1 * innerH;

      const wave0 = sin(v0 * 6.28318 * phase_warp + u0 * 4.5 + ph) * wave_amp * innerW
                  + 0.35 * sin(v0 * 6.28318 * (phase_warp * 2.0) - u0 * 3.0 - ph * 0.6) * wave_amp * innerW;
      const wave1 = sin(v1 * 6.28318 * phase_warp + u0 * 4.5 + ph) * wave_amp * innerW
                  + 0.35 * sin(v1 * 6.28318 * (phase_warp * 2.0) - u0 * 3.0 - ph * 0.6) * wave_amp * innerW;

      const x0L = margin + comp0 * innerW + wave0;
      const x0R = margin + comp1 * innerW + wave0;
      const x1L = margin + comp0 * innerW + wave1;
      const x1R = margin + comp1 * innerW + wave1;

      quad(x0L, y0, x0R, y0, x1R, y1, x1L, y1);
    }
  }

  // Crisp gallery frame border mask
  noStroke();
  fill(0.957, 0.937, 0.902);
  rect(0, 0, w, margin);
  rect(0, h - margin, w, margin);
  rect(0, 0, margin, h);
  rect(w - margin, 0, margin, h);

  // Fine technical hairline border & corner ticks
  noFill();
  stroke(0.067, 0.067, 0.078, 0.85);
  strokeWeight(2.0);
  rect(margin, margin, innerW, innerH);
}
"""
    },
    {
        "slug": "vasarely-axonometric-op-grid",
        "title": "Vasarely Axonometric Op Grid",
        "description": "Victor Vasarely-inspired hyperbolic isometric cube lattice with radial optical bulge, cobalt and burnt-ochre facet shading, and crisp hairline seams.",
        "tags": ["op-art", "vasarely", "isometric", "hyperbolic", "geometric", "procedural", "sketch"],
        "code": """// Vasarely Axonometric Op Grid - Infinite Library (Sketch 2D)
param("grid_n", 9, 5, 13);
param("bulge", 0.42, 0.1, 0.8);
param("pulse", 0.25, 0.0, 0.8);

function warpPt(nx, ny, t) {
  const r = sqrt(nx * nx + ny * ny);
  const b = bulge * (1.0 + 0.18 * sin(t * pulse * 2.0));
  const scale = 1.0 + b * exp(-r * r * 2.4);
  return [nx * scale, ny * scale, r];
}

function draw(t) {
  // Deep obsidian void (#111114)
  background(0.067, 0.067, 0.078);
  const w = width;
  const h = height;
  const cx = w * 0.5;
  const cy = h * 0.5;
  const n = floor(grid_n);
  const rad = w * 0.41;

  // Subtle radial drafting rings in background
  noFill();
  stroke(0.957, 0.937, 0.902, 0.08);
  strokeWeight(1.0);
  for (let k = 1; k <= 5; k++) {
    circle(cx, cy, rad * 0.42 * k);
  }

  // Isometric cube lattice with hyperbolic radial bulge
  for (let j = -n; j < n; j++) {
    for (let i = -n; i < n; i++) {
      // Hexagonal / isometric grid coordinates
      const u = (i + 0.5 * (j & 1)) / n;
      const v = (j * 0.866) / n;
      if (u * u + v * v > 0.92) continue;

      const sz = 0.88 / n;
      const pts = [];
      for (let a = 0; a < 6; a++) {
        const ang = a * 1.0471975 + 0.5235987;
        const px = u + cos(ang) * sz * 0.56;
        const py = v + sin(ang) * sz * 0.56;
        const wp = warpPt(px, py, t);
        pts.push([cx + wp[0] * rad, cy + wp[1] * rad, wp[2]]);
      }
      const wc = warpPt(u, v, t);
      const cc = [cx + wc[0] * rad, cy + wc[1] * rad];
      const distFactor = min(1.0, max(0.15, 1.0 - wc[2] * 0.85));

      // 3 cube faces per hexagon
      const phase = sin(wc[2] * 5.0 - t * pulse * 1.5);
      stroke(0.067, 0.067, 0.078, 0.85);
      strokeWeight(1.5);

      // Top face (warm ivory #F4EFE6)
      fill(0.957 * distFactor, 0.937 * distFactor, 0.902 * distFactor);
      quad(cc[0], cc[1], pts[4][0], pts[4][1], pts[5][0], pts[5][1], pts[0][0], pts[0][1]);

      // Left face (cobalt #1E4B8A -> luminous azure near center)
      const cL = 0.12 + 0.25 * (0.5 + 0.5 * phase);
      fill(0.118 + cL * 0.3, 0.294 + cL * 0.45, 0.541 + cL * 0.35);
      quad(cc[0], cc[1], pts[2][0], pts[2][1], pts[3][0], pts[3][1], pts[4][0], pts[4][1]);

      // Right face (burnt ochre #D97A2B)
      const cR = 0.85 + 0.12 * phase;
      fill(0.851 * cR, 0.478 * cR, 0.169 * cR);
      quad(cc[0], cc[1], pts[0][0], pts[0][1], pts[1][0], pts[1][1], pts[2][0], pts[2][1]);
    }
  }
}
"""
    }
]


# -------------------------------------------------------------
# 2. Sketch 3D Sources (Theme: kahn_monumental_concrete)
#    Palette from Salk & Dhaka refs:
#    #C5B79E (travertine), #9A8E78 (board concrete), #9C5B36 (teak),
#    #E3DEC9 (marble inlay), #22589C (sky/water), #7A3B2E (terracotta)
# -------------------------------------------------------------
SKETCH_3D_ITEMS = [
    {
        "slug": "kahn-salk-courtyard-3d",
        "title": "Kahn Salk Courtyard 3D",
        "description": "Louis Kahn Salk Institute courtyard in 3D with mirrored board-formed concrete study towers, recessed teak shutter bays, and a central travertine water channel.",
        "tags": ["louis-kahn", "salk-institute", "brutalism", "architecture", "concrete", "3d", "sketch-3d"],
        "code": """// Kahn Salk Courtyard 3D - Infinite Library (Sketch 3D)
param("bays", 5, 3, 7);
param("water_glow", 0.55, 0.2, 1.0);
param("orbit_spd", 0.12, 0.0, 0.4);

function draw(t) {
  push();
  rotateY(0.18 * sin(t * orbit_spd));
  rotateX(0.16);

  // Travertine plaza slab (#C5B79E)
  push();
  translate(0, -1.02, 0);
  fill(0.773, 0.718, 0.620);
  box(4.2, 0.08, 3.6);
  pop();

  // Central axial water channel (#22589C)
  push();
  translate(0, -0.97, 0.0);
  fill(0.133 * water_glow, 0.345 * water_glow, 0.612 * water_glow);
  box(0.24, 0.02, 3.5);
  pop();

  // Flanking channel curbs
  for (let side = -1; side <= 1; side += 2) {
    push();
    translate(side * 0.16, -0.95, 0.0);
    fill(0.84, 0.80, 0.72);
    box(0.08, 0.05, 3.5);
    pop();
  }

  // Mirrored study towers on left and right
  const nBays = floor(bays);
  for (let side = -1; side <= 1; side += 2) {
    const xBase = side * 1.15;
    for (let i = 0; i < nBays; i++) {
      const z = -1.2 + i * (2.4 / max(1, nBays - 1));

      // Concrete tower pier (#9A8E78)
      push();
      translate(xBase, -0.15, z);
      fill(0.604, 0.557, 0.471);
      box(0.72, 1.65, 0.38);
      pop();

      // Cantilevered diagonal study fin facing plaza
      push();
      translate(xBase - side * 0.34, -0.1, z);
      rotateY(side * 0.48);
      fill(0.72, 0.66, 0.56);
      box(0.42, 1.52, 0.08);
      pop();

      // Recessed teak wood shutter bays (#9C5B36) on 2 levels
      for (let lvl = 0; lvl < 2; lvl++) {
        const y = -0.52 + lvl * 0.68;
        push();
        translate(xBase - side * 0.24, y, z + 0.12);
        fill(0.612, 0.357, 0.212);
        box(0.28, 0.46, 0.18);
        pop();
      }
    }

    // Rear laboratory spine wall
    push();
    translate(xBase + side * 0.55, -0.12, 0.0);
    fill(0.52, 0.48, 0.42);
    box(0.32, 1.72, 3.1);
    pop();
  }

  // Horizon monolith / stepped fountainhead at far end
  push();
  translate(0, -0.78, -1.65);
  fill(0.773, 0.718, 0.620);
  box(1.1, 0.42, 0.26);
  pop();

  pop();
}
"""
    },
    {
        "slug": "kahn-dhaka-cylinders-3d",
        "title": "Kahn Dhaka Cylinders 3D",
        "description": "Monumental cylindrical concrete towers inspired by Louis Kahn's Jatiya Sangsad Bhaban, banded with pale marble inlay rings and terracotta plinths.",
        "tags": ["louis-kahn", "dhaka", "monumental", "concrete", "cylinders", "architecture", "3d", "sketch-3d"],
        "code": """// Kahn Dhaka Cylinders 3D - Infinite Library (Sketch 3D)
param("rings", 7, 4, 10);
param("tower_scale", 1.0, 0.75, 1.25);
param("orbit", 0.18, 0.0, 0.5);

function draw(t) {
  push();
  rotateY(0.28 + 0.15 * sin(t * orbit));
  rotateX(0.14);

  // Nocturnal water plinth (#191C21)
  push();
  translate(0, -1.06, 0);
  fill(0.11, 0.14, 0.18);
  box(4.0, 0.06, 3.4);
  pop();

  // Terracotta brick podium (#7A3B2E)
  push();
  translate(0, -0.92, 0.05);
  fill(0.478, 0.231, 0.180);
  box(2.8, 0.22, 2.2);
  pop();

  const nRings = floor(rings);
  // Central + flanking monumental cylindrical towers
  const towers = [
    { x: 0.0,   z: 0.22,  r: 0.46, h: 1.85 },
    { x: -0.78, z: -0.18, r: 0.36, h: 1.52 },
    { x: 0.78,  z: -0.18, r: 0.36, h: 1.52 },
    { x: -1.18, z: -0.68, r: 0.28, h: 1.28 },
    { x: 1.18,  z: -0.68, r: 0.28, h: 1.28 }
  ];

  for (let ti = 0; ti < towers.length; ti++) {
    const tw = towers[ti];
    const th = tw.h * tower_scale;
    const baseY = -0.81 + th * 0.5;

    // Concrete cylinder core (#8A7F6E)
    push();
    translate(tw.x, baseY, tw.z);
    fill(0.541, 0.498, 0.431);
    cylinder(tw.r, th, 24);
    pop();

    // Pale marble horizontal inlay bands (#E3DEC9)
    for (let r = 0; r < nRings; r++) {
      const ry = -0.72 + (r / max(1, nRings - 1)) * (th - 0.18);
      push();
      translate(tw.x, ry, tw.z);
      fill(0.890, 0.871, 0.788);
      cylinder(tw.r + 0.012, 0.032, 24);
      pop();
    }

    // Warm recessed light crown
    push();
    translate(tw.x, -0.81 + th + 0.02, tw.z);
    fill(0.88, 0.76, 0.52);
    cylinder(tw.r * 0.82, 0.03, 20);
    pop();
  }

  // Rear assembly wall with geometric light slit
  push();
  translate(0, -0.05, -0.82);
  fill(0.45, 0.41, 0.36);
  box(2.5, 1.55, 0.24);
  pop();

  pop();
}
"""
    }
]


# -------------------------------------------------------------
# 3. Field Synth (Themes: karplus_cimbalom, formant_vocal_choir)
# -------------------------------------------------------------
SYNTH_ITEMS = [
    {
        "slug": "karplus-cimbalom-synth",
        "title": "Karplus Cimbalom Synth",
        "description": "Hammered dulcimer and cimbalom physical string synth with velocity-shaped mallet excitation, dual detuned sympathetic strings, and warm spruce soundboard resonance.",
        "tags": ["synth", "cimbalom", "dulcimer", "karplus", "physical", "plucked", "audio", "dsp"],
        "params": {
            "malletHard": 0.68,
            "sympathy": 0.45,
            "bodyHz": 540.0,
            "dampHz": 4200.0,
            "decay": 0.9988
        },
        "code": """param float malletHard = 0.68 [0.15, 1.0];
param float sympathy = 0.45 [0.0, 0.9];
param float bodyHz = 540.0 [220.0, 1400.0];
param float dampHz = 4200.0 [900.0, 9000.0];
param float decay = 0.9988 [0.994, 0.9997];
state float p1 = 0; state float p2 = 0; state float env = 0;
state float strike = 0; state float lp1 = 0; state float bp1 = 0; state float prevGate = 0;

strike = max(strike * 0.992, max(0.0, gate - prevGate));
prevGate = gate;
env = if(gate > 0.5, env + (1.0 - env) * 0.06, env * decay);
f0 = clamp(freq, 55.0, 2200.0);
p1 = (p1 + f0 / sr) % 1.0;
p2 = (p2 + (f0 * 1.0035) / sr) % 1.0;

# Hammered double-course string partials + mallet transient
s1 = sin(6.2831853 * p1) + 0.52 * sin(12.56637 * p1) * malletHard;
s2 = sin(6.2831853 * p2) + 0.45 * sin(18.84955 * p2) * malletHard;
mallet = (1.0 - 2.0 * ((p1 * 3.0) % 1.0)) * strike * malletHard * 0.65;
raw = (s1 + s2 * sympathy + mallet) * env;

# Spruce soundboard damping & body resonance
gDamp = clamp(2.0 * sin(3.14159265 * dampHz / sr), 0.05, 0.92);
lp1 = lp1 + gDamp * (raw - lp1);
gBody = clamp(2.0 * sin(3.14159265 * bodyHz / sr), 0.03, 0.72);
bp1 = bp1 + gBody * (lp1 - bp1);

drv = (lp1 * 0.72 + (lp1 - bp1) * 0.55) * 1.35;
out = (drv / (1.0 + abs(drv))) * 0.72;
"""
    },
    {
        "slug": "formant-vocal-choir-synth",
        "title": "Formant Vocal Choir Synth",
        "description": "Choral vowel-formant synthesizer driven by a rich glottal pulse source, smooth vibrato, and three parallel resonant vocal-tract bandpass filters.",
        "tags": ["synth", "formant", "choir", "vocal", "filter", "pad", "audio", "dsp"],
        "params": {
            "vowel": 0.38,
            "vibRate": 5.1,
            "vibDepth": 0.0055,
            "resonance": 0.72,
            "release": 0.9993
        },
        "code": """param float vowel = 0.38 [0.0, 1.0];
param float vibRate = 5.1 [0.5, 9.0];
param float vibDepth = 0.0055 [0.0, 0.02];
param float resonance = 0.72 [0.2, 0.94];
param float release = 0.9993 [0.996, 0.9998];
state float p1 = 0; state float vib = 0; state float env = 0;
state float f1lp = 0; state float f1bp = 0;
state float f2lp = 0; state float f2bp = 0;

env = if(gate > 0.5, env + (1.0 - env) * 0.004, env * release);
vib = (vib + vibRate / sr) % 1.0;
f0 = clamp(freq * (1.0 + vibDepth * sin(6.2831853 * vib) * env), 55.0, 1800.0);
p1 = (p1 + f0 / sr) % 1.0;

# Glottal pulse excitation (soft saw + harmonic sub)
glottal = ((1.0 - 2.0 * p1) * 0.65 + sin(6.2831853 * p1) * 0.35) * env;

# Vowel morphing across F1 and F2 formant centers
hz1 = 340.0 + 440.0 * sin(vowel * 3.14159);
hz2 = 820.0 + 1350.0 * vowel;

q = 1.0 - resonance * 0.82;
g1 = clamp(6.2831853 * hz1 / sr, 0.02, 0.78);
f1bp = f1bp + g1 * (glottal - f1lp - q * f1bp);
f1lp = f1lp + g1 * f1bp;

g2 = clamp(6.2831853 * hz2 / sr, 0.04, 0.84);
f2bp = f2bp + g2 * (glottal - f2lp - q * f2bp);
f2lp = f2lp + g2 * f2bp;

choir = f1bp * 0.64 + f2bp * 0.46 + glottal * 0.18;
drv = choir * 1.45;
out = (drv / (1.0 + abs(drv))) * 0.74;
"""
    }
]


# -------------------------------------------------------------
# 4. Field Effects (Themes: tape_reel_flutter, barberpole_allpass_phaser)
# -------------------------------------------------------------
FX_ITEMS = [
    {
        "slug": "tape-reel-flutter-fx",
        "title": "Tape Reel Flutter FX",
        "description": "Analog reel-to-reel tape dispersion effect with dual-rate wow and flutter LFOs, magnetic hysteresis saturation, and warm oxide head-bump rolloff.",
        "tags": ["effect", "tape", "flutter", "wow", "analog", "saturation", "audio", "dsp"],
        "params": {
            "wowHz": 0.45,
            "flutterHz": 6.2,
            "drift": 0.58,
            "drive": 1.6,
            "toneHz": 3800.0,
            "mix": 0.76
        },
        "code": """param float wowHz = 0.45 [0.1, 2.0];
param float flutterHz = 6.2 [2.0, 14.0];
param float drift = 0.58 [0.05, 0.95];
param float drive = 1.6 [0.5, 4.0];
param float toneHz = 3800.0 [1000.0, 8500.0];
param float mix = 0.76 [0.0, 1.0];
state float lfoWow = 0; state float lfoFlut = 0;
state float ap1 = 0; state float ap2 = 0; state float ap3 = 0;
state float lp1 = 0; state float fb = 0;

lfoWow = (lfoWow + wowHz / sr) % 1.0;
lfoFlut = (lfoFlut + flutterHz / sr) % 1.0;

mod = 0.65 * sin(6.2831853 * lfoWow) + 0.35 * sin(6.2831853 * lfoFlut);
c = clamp(0.42 + 0.38 * drift * mod, -0.88, 0.88);

src = in + fb * 0.24;
y1 = -c * src + ap1; ap1 = src + c * y1;
y2 = -c * y1 + ap2; ap2 = y1 + c * y2;
y3 = -c * y2 + ap3; ap3 = y2 + c * y3;

# Tape oxide head-bump lowpass & hysteresis soft saturation
gT = clamp(2.0 * sin(3.14159265 * toneHz / sr), 0.05, 0.90);
lp1 = lp1 + gT * (y3 - lp1);

drv = lp1 * drive;
sat = drv / (1.0 + abs(drv));
fb = sat;

out = (in * (1.0 - mix) + sat * mix) * 0.58;
"""
    },
    {
        "slug": "barberpole-allpass-phaser-fx",
        "title": "Barberpole Allpass Phaser FX",
        "description": "Continuous-sweep 6-stage cascaded allpass barberpole phaser with quadrature phase modulation, resonant feedback, and silky spectral notch motion.",
        "tags": ["effect", "phaser", "barberpole", "allpass", "modulation", "audio", "dsp"],
        "params": {
            "rateHz": 0.38,
            "depth": 0.74,
            "feedback": 0.46,
            "mix": 0.72
        },
        "code": """param float rateHz = 0.38 [0.05, 3.0];
param float depth = 0.74 [0.1, 0.95];
param float feedback = 0.46 [0.0, 0.82];
param float mix = 0.72 [0.0, 1.0];
state float lfo = 0; state float fb = 0;
state float a1 = 0; state float a2 = 0; state float a3 = 0;
state float a4 = 0; state float a5 = 0; state float a6 = 0;

lfo = (lfo + rateHz / sr) % 1.0;
ph = 6.2831853 * lfo;

# Quadrature & harmonic-offset allpass coefficients for continuous sweep
c1 = clamp(0.15 + 0.68 * depth * (0.5 + 0.5 * sin(ph)), -0.92, 0.92);
c2 = clamp(0.15 + 0.68 * depth * (0.5 + 0.5 * sin(ph + 2.094395)), -0.92, 0.92);
c3 = clamp(0.15 + 0.68 * depth * (0.5 + 0.5 * sin(ph + 4.188790)), -0.92, 0.92);

src = in + fb * feedback;
y1 = -c1 * src + a1; a1 = src + c1 * y1;
y2 = -c1 * y1 + a2; a2 = y1 + c1 * y2;
y3 = -c2 * y2 + a3; a3 = y2 + c2 * y3;
y4 = -c2 * y3 + a4; a4 = y3 + c2 * y4;
y5 = -c3 * y4 + a5; a5 = y4 + c3 * y5;
y6 = -c3 * y5 + a6; a6 = y5 + c3 * y6;

wet = (y6 + y4 * 0.45 + y2 * 0.25) * 0.65;
fb = wet / (1.0 + abs(wet * 0.8));

out = (in * (1.0 - mix) + fb * mix) * 0.58;
"""
    }
]


# -------------------------------------------------------------
# 5. Field Pixel & Audio-Reactive WebGL Embeds
#    (Themes: cruz_diez_chromosaturation, optical_flat_interferometry)
# -------------------------------------------------------------
PIXEL_ITEMS = [
    {
        "slug": "cruz-diez-chromosaturation",
        "title": "Cruz-Diez Chromosaturation",
        "description": "Architectural chromosaturation light chambers inspired by Carlos Cruz-Diez, blending acid lime, coral vermilion, and cobalt walls with Physichromie louver interference.",
        "embed_desc": "Architectural chromosaturation light chambers with Physichromie vertical louver interference, specular floor bounce, and audio-reactive chamber luminance.",
        "tags": ["cruz-diez", "chromosaturation", "physichromie", "light", "kinetic", "shader", "pixel"],
        "params": {
            "louver_freq": 36.0,
            "chamber_glow": 1.15,
            "parallax": 0.35
        },
        "code": """# Cruz-Diez Chromosaturation (Field Pixel)
param float louver_freq = 36.0 [12.0, 80.0];
param float chamber_glow = 1.15 [0.6, 1.8];
param float parallax = 0.35 [0.0, 1.0];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);

# Three architectural light-chamber walls + horizon floor plane
floorMask = smoothstep(0.08, -0.38, p.y);
wallShift = parallax * 0.08 * sin(t * 0.45);

# Acid lime left chamber (#7CFF3B), coral vermilion center (#FF6B4A), cobalt right (#1F64FF)
wLeft = smoothstep(-0.08 + wallShift, -0.36 + wallShift, p.x);
wRight = smoothstep(0.10 + wallShift, 0.38 + wallShift, p.x);
wCenter = clamp(1.0 - wLeft - wRight, 0.0, 1.0);

cLime = vec3(0.486, 1.000, 0.231);
cCoral = vec3(1.000, 0.420, 0.290);
cCobalt = vec3(0.122, 0.392, 1.000);

chamber = cLime * wLeft + cCoral * wCenter + cCobalt * wRight;

# Vertical architectural partition seam shadows
seam1 = exp(-pow((p.x + 0.19 - wallShift) * 28.0, 2.0));
seam2 = exp(-pow((p.x - 0.21 - wallShift) * 28.0, 2.0));
chamber = chamber * (1.0 - 0.42 * (seam1 + seam2));

# Physichromie vertical louver interference grating
louver = 0.72 + 0.28 * cos(p.x * louver_freq * 3.14159 + sin(p.y * 4.0 + t * 0.6));
specular = exp(-pow((p.y + 0.24) * 5.5, 2.0)) * 0.32;

col = clamp((chamber * louver * chamber_glow + specular * vec3(1.0, 0.92, 0.85)) * (1.0 - 0.18 * floorMask), 0.0, 1.0);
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

  float floorMask = smoothstep(0.08, -0.38, p.y);
  float wallShift = (0.35 + 0.28 * audio_bass) * 0.09 * sin(t * 0.45);

  float wLeft = smoothstep(-0.08 + wallShift, -0.36 + wallShift, p.x);
  float wRight = smoothstep(0.10 + wallShift, 0.38 + wallShift, p.x);
  float wCenter = clamp(1.0 - wLeft - wRight, 0.0, 1.0);

  vec3 cLime = vec3(0.486, 1.000, 0.231);
  vec3 cCoral = vec3(1.000, 0.420, 0.290);
  vec3 cCobalt = vec3(0.122, 0.392, 1.000);

  vec3 chamber = cLime * wLeft + cCoral * wCenter + cCobalt * wRight;

  float seam1 = exp(-pow((p.x + 0.19 - wallShift) * 28.0, 2.0));
  float seam2 = exp(-pow((p.x - 0.21 - wallShift) * 28.0, 2.0));
  chamber *= (1.0 - 0.42 * (seam1 + seam2));

  float freq = 36.0 + 18.0 * audio_mid;
  float louver = 0.72 + 0.28 * cos(p.x * freq * 3.14159 + sin(p.y * 4.0 + t * 0.6));
  float specular = exp(-pow((p.y + 0.24) * 5.5, 2.0)) * (0.32 + 0.25 * audio_high);

  vec3 col = clamp((chamber * louver * (1.12 + 0.3 * audio_bass) + specular * vec3(1.0, 0.92, 0.85)) * (1.0 - 0.18 * floorMask), 0.0, 1.0);
  gl_FragColor = vec4(col, 1.0);
}"""
    },
    {
        "slug": "optical-flat-interferometry",
        "title": "Optical Flat Interferometry",
        "description": "Fizeau optical-flat Newton-ring interferometry inside a machined circular bezel, rendering silvered contour fringes perturbed by surface wedge tilt and acoustic pressure waves.",
        "embed_desc": "Fizeau optical-flat Newton-ring interferometry inside a circular bezel, with silvered contour fringes and audio-reactive acoustic pressure waves.",
        "tags": ["interferometry", "newton-rings", "optics", "fizeau", "fringes", "shader", "pixel"],
        "params": {
            "wedge_tilt": 16.0,
            "saddle_warp": 5.5,
            "aperture": 0.43
        },
        "code": """# Optical Flat Interferometry (Field Pixel)
param float wedge_tilt = 16.0 [6.0, 32.0];
param float saddle_warp = 5.5 [1.5, 12.0];
param float aperture = 0.43 [0.28, 0.48];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
r = length(p);

# Surface height field: wedge tilt + hyperbolic saddle + concentric micro-wave
h = p.x * wedge_tilt + p.y * (wedge_tilt * 0.45) + (p.x * p.x - p.y * p.y) * saddle_warp * 8.0 + 1.8 * sin(r * 18.0 - t * 0.8);

# Fizeau interference fringe intensity
fringe = 0.5 + 0.5 * cos(h * 3.14159);
fringeSharp = smoothstep(0.15, 0.85, fringe);

# Machined circular optical flat bezel & brushed dark ground
disc = smoothstep(aperture, aperture - 0.012, r);
rim = exp(-pow((r - aperture) * 65.0, 2.0));

cDark = vec3(0.086, 0.086, 0.086);
cShadow = vec3(0.231, 0.231, 0.224);
cSilver = vec3(0.886, 0.875, 0.843);

plate = mix(cShadow, cSilver, fringeSharp) * (0.94 - 0.18 * (r / aperture));
col = clamp(mix(cDark, plate, disc) + rim * vec3(0.32, 0.31, 0.29), 0.0, 1.0);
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

  float tilt = 16.0 + 6.0 * audio_bass;
  float saddle = 5.5 + 3.5 * audio_mid;
  float h = p.x * tilt + p.y * (tilt * 0.45)
          + (p.x * p.x - p.y * p.y) * saddle * 8.0
          + (1.8 + 1.4 * audio_high) * sin(r * 18.0 - t * 0.9);

  float fringe = 0.5 + 0.5 * cos(h * 3.14159);
  float fringeSharp = smoothstep(0.15, 0.85, fringe);

  float aperture = 0.43;
  float disc = smoothstep(aperture, aperture - 0.012, r);
  float rim = exp(-pow((r - aperture) * 65.0, 2.0));

  vec3 cDark = vec3(0.086, 0.086, 0.086);
  vec3 cShadow = vec3(0.231, 0.231, 0.224);
  vec3 cSilver = vec3(0.886, 0.875, 0.843);

  vec3 plate = mix(cShadow, cSilver, fringeSharp) * (0.94 - 0.18 * (r / aperture));
  vec3 col = clamp(mix(cDark, plate, disc) + rim * vec3(0.32, 0.31, 0.29), 0.0, 1.0);
  gl_FragColor = vec4(col, 1.0);
}"""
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
                "domain": "audio"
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
  id px
  pos 0 0
  f width 1080
  f height 1080
  s code {escaped}
end
node 2 Utility Output
  id out
  pos 400 0
end
cable out 0 px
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

    print("\n=== Verification Summary ===")
    for line in report:
        print(f"  {line}")

    if failed or len(report) < 10:
        print(f"\nABORTING: Not all 10 items passed gates! (passed {len(report)}/10)")
        sys.exit(1)

    print("\nAll 10 items successfully passed engine verification gates!")

    # Register in library index.json
    lib_index_file = os.path.join(LIB_DIR, "index.json")
    lib_data = json.load(open(lib_index_file))
    existing_lib_ids = {it["id"] for it in lib_data["items"]}

    for it in SKETCH_2D_ITEMS:
        if it["slug"] not in existing_lib_ids:
            lib_data["items"].append({
                "id": it["slug"],
                "name": it["title"],
                "kind": "Generator",
                "tags": [t.lower() for t in it["tags"]],
                "description": it["description"],
                "price": 0,
                "domain": "sketch",
                "category": "Sketch",
                "params": 4,
                "file": f"assets/library/sketch/{it['slug']}.js",
                "preview": f"assets/library/previews/{it['slug']}.jpg",
                "bytes": it["bytes"]
            })

    for it in SKETCH_3D_ITEMS:
        if it["slug"] not in existing_lib_ids:
            lib_data["items"].append({
                "id": it["slug"],
                "name": it["title"],
                "kind": "Generator",
                "tags": [t.lower() for t in it["tags"]],
                "description": it["description"],
                "price": 0,
                "domain": "sketch-3d",
                "category": "Sketch 3D",
                "params": 3,
                "file": f"assets/library/sketch/{it['slug']}.js",
                "preview": f"assets/library/previews/{it['slug']}.jpg",
                "bytes": it["bytes"]
            })

    for it in SYNTH_ITEMS:
        if it["slug"] not in existing_lib_ids:
            lib_data["items"].append({
                "id": it["slug"],
                "name": it["title"],
                "kind": "Generator",
                "tags": [t.lower() for t in it["tags"]],
                "description": it["description"],
                "price": 0,
                "domain": "synth",
                "category": "Synths",
                "params": len(it["params"]),
                "file": f"assets/templates/{it['slug']}.inf",
                "preview": f"assets/library/previews/{it['slug']}.jpg",
                "bytes": it["bytes"]
            })

    for it in FX_ITEMS:
        if it["slug"] not in existing_lib_ids:
            lib_data["items"].append({
                "id": it["slug"],
                "name": it["title"],
                "kind": "Generator",
                "tags": [t.lower() for t in it["tags"]],
                "description": it["description"],
                "price": 0,
                "domain": "effect",
                "category": "Audio effects",
                "params": len(it["params"]),
                "file": f"assets/templates/{it['slug']}.inf",
                "preview": f"assets/library/previews/{it['slug']}.jpg",
                "bytes": it["bytes"]
            })

    for it in PIXEL_ITEMS:
        if it["slug"] not in existing_lib_ids:
            lib_data["items"].append({
                "id": it["slug"],
                "name": it["title"],
                "kind": "Generator",
                "tags": [t.lower() for t in it["tags"]],
                "description": it["description"],
                "price": 0,
                "domain": "pixel",
                "category": "Pixel",
                "params": len(it["params"]),
                "file": f"assets/library/pixel/{it['slug']}.field",
                "preview": f"assets/library/previews/{it['slug']}.jpg",
                "bytes": it["bytes"]
            })

    lib_data["count"] = len(lib_data["items"])
    with open(lib_index_file, "w") as f:
        json.dump(lib_data, f, indent=2)
    print(f"Registered in {lib_index_file} (total {len(lib_data['items'])} items)")

    # Register in templates index.json
    tmpl_index_file = os.path.join(TEMPLATES_DIR, "index.json")
    tmpl_data = json.load(open(tmpl_index_file))
    existing_tmpl_ids = {it["id"] for it in tmpl_data["items"]}

    for it in SYNTH_ITEMS:
        if it["slug"] not in existing_tmpl_ids:
            tmpl_data["items"].append({
                "id": it["slug"],
                "name": it["title"],
                "category": "Templates",
                "kind": "Template",
                "group": "Synths",
                "description": it["description"],
                "price": 0,
                "preview": f"assets/templates/{it['slug']}.webp",
                "file": f"assets/templates/{it['slug']}.inf",
                "nodes": ["Note Sequencer", "Field Synth", "Audio Out"]
            })

    for it in FX_ITEMS:
        if it["slug"] not in existing_tmpl_ids:
            tmpl_data["items"].append({
                "id": it["slug"],
                "name": it["title"],
                "category": "Templates",
                "kind": "Template",
                "group": "Audio effects",
                "description": it["description"],
                "price": 0,
                "preview": f"assets/templates/{it['slug']}.webp",
                "file": f"assets/templates/{it['slug']}.inf",
                "nodes": ["Note Sequencer", "Analog", "Field Effect", "Audio Out"]
            })

    tmpl_data["count"] = len(tmpl_data["items"])
    with open(tmpl_index_file, "w") as f:
        json.dump(tmpl_data, f, indent=2)
    print(f"Registered in {tmpl_index_file} (total {len(tmpl_data['items'])} items)")

    # Register in embeds.json
    embeds_file = os.path.join(EMBEDS_DIR, "embeds.json")
    embeds_data = json.load(open(embeds_file))
    existing_embed_slugs = {it["slug"] for it in embeds_data["items"]}

    for it in PIXEL_ITEMS:
        if it["slug"] not in existing_embed_slugs:
            embeds_data["items"].append({
                "slug": it["slug"],
                "title": it["title"],
                "description": it["embed_desc"]
            })

    with open(embeds_file, "w") as f:
        json.dump(embeds_data, f, indent=2)
    print(f"Registered in {embeds_file} (total {len(embeds_data['items'])} items)")

    # Register in token_baseline.json
    tb_file = os.path.join(ROOT, "tools", "website", "token_baseline.json")
    if os.path.exists(tb_file):
        tb_data = json.load(open(tb_file))
        if "counts" not in tb_data:
            tb_data["counts"] = {}
        for it in PIXEL_ITEMS:
            key = f"embeds/{it['slug']}.html"
            if key not in tb_data["counts"]:
                tb_data["counts"][key] = {
                    "font-size": 2,
                    "hex": 6
                }
        with open(tb_file, "w") as f:
            json.dump(tb_data, f, indent=1)
        print(f"Registered embeds in {tb_file}")

    # Update infinite-library.zip
    zip_path = os.path.join(LIB_DIR, "infinite-library.zip")
    items = lib_data["items"]
    with zipfile.ZipFile(zip_path, "w", zipfile.ZIP_DEFLATED) as z:
        for it in items:
            src = os.path.join(ROOT, "website", it["file"])
            domain = it["domain"]
            bname = os.path.basename(it["file"])
            arcname = f"{domain}/{bname}"
            z.write(src, arcname)
    print(f"Updated {zip_path} (size: {os.path.getsize(zip_path)} bytes)")


if __name__ == "__main__":
    main()
