#!/usr/bin/env python3
"""Build and Gate Runner for Creative Expansion Pack 71.
Generates 10 items across the 5 core creative families:
1. Sketch 2D (ise-katagami-stencil, dodecagonal-quasicrystal-grid)
2. Sketch 3D (weaire-phelan-foam-3d, prouve-folded-portal-3d)
3. Field Synth (ppg-wave-sweep-synth, cimbalom-hammered-synth)
4. Field Effects (h910-harmonizer-delay-fx, watkins-copicat-multihead-fx)
5. Field Pixel & Embeds (cherenkov-phase-cone, ammann-beenker-quasicrystal)
"""
import os
import sys
import json
import subprocess
import zipfile
from PIL import Image, ImageStat, ImageFilter

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
CANDIDATE_BINS = [
    os.path.join(ROOT, "build", "Infinite.app", "Contents", "MacOS", "Infinite"),
    "/Users/namansoni/Infinite/perfhunt-state/base-d5a7650d.app/Contents/MacOS/Infinite",
    "/Users/namansoni/Infinite/repo/build/Infinite.app/Contents/MacOS/Infinite",
    os.path.expanduser("~/.local/bin/Infinite"),
]
BIN = next((b for b in CANDIDATE_BINS if os.path.exists(b)), CANDIDATE_BINS[0])
CMD = [BIN, "--cli"] if ".app/" in BIN else [BIN]

LIB_DIR = os.path.join(ROOT, "website", "assets", "library")
SKETCH_DIR = os.path.join(LIB_DIR, "sketch")
PIXEL_DIR = os.path.join(LIB_DIR, "pixel")
PREVIEWS_DIR = os.path.join(LIB_DIR, "previews")
THUMBS_DIR = os.path.join(LIB_DIR, "thumbs")
TEMPLATES_DIR = os.path.join(ROOT, "website", "assets", "templates")
EMBEDS_DIR = os.path.join(ROOT, "website", "embeds")

TMP_DIR = "/tmp/pack71_build"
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
        "slug": "ise-katagami-stencil",
        "title": "Ise Katagami Stencil",
        "description": "Traditional Ise Katagami persimmon-tanned washi resist stencil with radial chrysanthemum perforations, silk-thread reinforcement grid, and kiribori stipple rings.",
        "tags": ["katagami", "stencil", "japanese", "perforation", "textile", "pattern", "sketch"],
        "code": """// Ise Katagami Stencil - Infinite Library (Sketch 2D)
param("rosettes", 5, 3, 8);
param("petals", 24, 12, 36);
param("drift", 0.22, 0.0, 0.8);
param("stipple", 18, 8, 32);

function draw(t) {
  // Deep kakishibu persimmon-tanned washi ground (#1E1916)
  background(0.118, 0.098, 0.086);
  const w = width;
  const h = height;

  // Fine silk-thread reinforcement grid (itoire)
  strokeWeight(0.8);
  stroke(0.48, 0.32, 0.21, 0.24);
  const nGrid = 28;
  for (let i = 1; i < nGrid; i++) {
    const p = (i / nGrid) * w;
    line(p, 0, p, h);
    line(0, p, w, p);
  }

  // Secondary karakusa cloud-scroll stencil arcs
  noFill();
  strokeWeight(1.8);
  stroke(0.918, 0.894, 0.843, 0.30);
  const nScroll = 14;
  for (let s = 0; s < nScroll; s++) {
    const sx = w * ((s * 0.618033) % 1.0);
    const sy = h * (((s * 0.381966) + 0.13) % 1.0);
    const sr = w * (0.045 + (s % 3) * 0.022);
    beginShape();
    for (let k = 0; k <= 28; k++) {
      const a = (k / 28) * 4.4 + s * 1.1 + sin(t * drift + s) * 0.15;
      const r = sr * (0.32 + 0.68 * (k / 28));
      vertex(sx + cos(a) * r, sy + sin(a) * r);
    }
    endShape();
  }

  // Primary perforated kiku chrysanthemum medallions
  const nRos = Math.floor(rosettes);
  const nPet = Math.floor(petals);
  const centers = [
    [0.50, 0.50, 0.23],
    [0.21, 0.23, 0.17],
    [0.79, 0.25, 0.16],
    [0.23, 0.78, 0.17],
    [0.78, 0.77, 0.18],
    [0.50, 0.14, 0.12],
    [0.14, 0.52, 0.12],
    [0.86, 0.50, 0.12]
  ];

  for (let c = 0; c < min(nRos + 2, centers.length); c++) {
    const cx = w * centers[c][0];
    const cy = h * centers[c][1];
    const R = w * centers[c][2];
    const spin = t * drift * (c % 2 === 0 ? 0.28 : -0.22) + c * 0.4;

    // Outer kiribori drill-punched dot ring
    noStroke();
    const nDots = Math.floor(stipple);
    for (let d = 0; d < nDots; d++) {
      const a = (d / nDots) * TAU - spin * 0.5;
      const dr = R * 1.08;
      fill(0.831, 0.294, 0.196, 0.85);
      circle(cx + cos(a) * dr, cy + sin(a) * dr, R * 0.055);
    }

    // Ivory resist-cut radial petals (#EAE4D7)
    noFill();
    strokeWeight(max(1.4, R * 0.022));
    stroke(0.918, 0.894, 0.843, 0.94);
    for (let p = 0; p < nPet; p++) {
      const a0 = (p / nPet) * TAU + spin;
      const a1 = a0 + (TAU / nPet) * 0.46;
      const rIn = R * 0.26;
      const rOut = R * 0.96;
      beginShape();
      vertex(cx + cos(a0) * rIn, cy + sin(a0) * rIn);
      vertex(cx + cos(a0) * rOut, cy + sin(a0) * rOut);
      vertex(cx + cos((a0 + a1) * 0.5) * (rOut * 1.04), cy + sin((a0 + a1) * 0.5) * (rOut * 1.04));
      vertex(cx + cos(a1) * rOut, cy + sin(a1) * rOut);
      vertex(cx + cos(a1) * rIn, cy + sin(a1) * rIn);
      endShape();
    }

    // Inner stamen collar & center perforation
    strokeWeight(2.0);
    stroke(0.918, 0.894, 0.843, 0.9);
    circle(cx, cy, R * 0.48);
    fill(0.831, 0.294, 0.196, 0.92);
    noStroke();
    circle(cx, cy, R * 0.16);
  }
}""",
    },
    {
        "slug": "dodecagonal-quasicrystal-grid",
        "title": "Dodecagonal Quasicrystal Grid",
        "description": "12-fold Stampfli dodecagonal quasicrystal lattice interleaving vermilion and carbon ink point sets with aperiodic concentric modulation rings on archival paper.",
        "tags": ["quasicrystal", "dodecagonal", "aperiodic", "lattice", "moire", "plotter", "sketch"],
        "code": """// Dodecagonal Quasicrystal Grid - Infinite Library (Sketch 2D)
param("shells", 7, 4, 10);
param("phason", 0.35, 0.0, 1.0);
param("speed", 0.3, 0.0, 1.0);
param("scale", 0.88, 0.5, 1.2);

function draw(t) {
  // Warm archival stone-cream paper (#E4DFD3) so mean luma stays below 228
  background(0.894, 0.875, 0.827);
  const w = width;
  const h = height;
  const cx = w * 0.5;
  const cy = h * 0.5;
  const R = min(w, h) * 0.44 * scale;

  // Fine radial 12-fold construction axes
  strokeWeight(0.8);
  stroke(0.55, 0.53, 0.49, 0.28);
  for (let k = 0; k < 12; k++) {
    const a = (k / 12) * TAU;
    line(cx + cos(a) * R * 0.08, cy + sin(a) * R * 0.08, cx + cos(a) * R * 1.08, cy + sin(a) * R * 1.08);
  }

  // Dual interleaved 12-fold quasicrystal vertex rings (Carbon Ink & Vermilion)
  const nShells = Math.floor(shells);
  const shiftA = sin(t * speed) * phason * 0.14;

  for (let s = 1; s <= nShells; s++) {
    const u = s / nShells;
    const rad = R * (0.14 + u * 0.86);
    const nPts = 12 * s;

    // Carbon ink strut ring
    noFill();
    strokeWeight(1.8);
    stroke(0.078, 0.082, 0.094, 0.65);
    beginShape();
    for (let i = 0; i <= nPts; i++) {
      const a = (i / nPts) * TAU + (s % 2) * (PI / 12);
      const rMod = rad * (1.0 + 0.055 * cos(12.0 * a + t * speed * 0.6));
      vertex(cx + cos(a) * rMod, cy + sin(a) * rMod);
    }
    endShape();

    // Interleaved nodes
    noStroke();
    for (let i = 0; i < nPts; i++) {
      const a = (i / nPts) * TAU + (s % 2) * (PI / 12);
      const rMod = rad * (1.0 + 0.055 * cos(12.0 * a + t * speed * 0.6));
      const x1 = cx + cos(a) * rMod;
      const y1 = cy + sin(a) * rMod;

      // Carbon ink dot (#141518)
      fill(0.078, 0.082, 0.094, 0.94);
      circle(x1, y1, w * (0.015 - u * 0.005));

      // Phason-shifted vermilion twin (#D92323)
      const a2 = a + shiftA + PI / 12;
      const rMod2 = rad * (0.965 + 0.065 * sin(12.0 * a2 - t * speed * 0.5));
      const x2 = cx + cos(a2) * rMod2;
      const y2 = cy + sin(a2) * rMod2;
      fill(0.851, 0.137, 0.137, 0.90);
      circle(x2, y2, w * (0.014 - u * 0.0045));

      // Connect close phason pairs with hairline vector
      if ((i + s) % 3 === 0) {
        strokeWeight(0.9);
        stroke(0.078, 0.082, 0.094, 0.32);
        line(x1, y1, x2, y2);
        noStroke();
      }
    }
  }

  // Outer crisp framing ring & index ticks
  noFill();
  strokeWeight(2.2);
  stroke(0.078, 0.082, 0.094, 0.9);
  circle(cx, cy, R * 2.16);
}""",
    },
]

# -------------------------------------------------------------
# 2. Sketch 3D Sources
# -------------------------------------------------------------
SKETCH_3D_ITEMS = [
    {
        "slug": "weaire-phelan-foam-3d",
        "title": "Weaire-Phelan Foam 3D",
        "description": "Weaire-Phelan minimal-surface foam cluster combining irregular dodecahedral and tetrakaidecahedral steel cells against a dark concrete plinth.",
        "tags": ["weaire-phelan", "foam", "polyhedra", "minimal-surface", "architecture", "3d"],
        "code": """// Weaire-Phelan Foam 3D - Infinite Library (Sketch 3D)
param("cells", 14, 6, 20);
param("spread", 1.15, 0.7, 1.6);
param("spin", 0.22, 0.0, 0.6);

function draw(t) {
  rotateX(0.58);
  rotateZ(t * spin + 0.42);

  // Architectural board-formed concrete base plinth
  push();
  translate(0, 0, -0.92);
  fill(0.28, 0.27, 0.25);
  box(2.8, 2.8, 0.10);
  pop();

  // Cluster of alternating polyhedral foam cells
  const offsets = [
    [0.0, 0.0, 0.15, 0.42, 0],
    [0.62, 0.18, 0.02, 0.36, 1],
    [-0.58, 0.24, 0.08, 0.37, 1],
    [0.14, 0.62, 0.04, 0.35, 0],
    [-0.18, -0.60, 0.10, 0.38, 1],
    [0.54, -0.48, -0.18, 0.33, 0],
    [-0.56, -0.44, -0.22, 0.34, 0],
    [0.08, 0.12, 0.68, 0.34, 1],
    [0.44, 0.48, 0.46, 0.30, 0],
    [-0.46, 0.44, 0.44, 0.31, 1],
    [0.36, -0.36, 0.50, 0.29, 1],
    [-0.38, -0.34, 0.48, 0.30, 0],
    [0.82, -0.14, -0.38, 0.28, 1],
    [-0.80, 0.08, -0.36, 0.28, 0]
  ];

  const nCells = min(Math.floor(cells), offsets.length);
  for (let i = 0; i < nCells; i++) {
    const o = offsets[i];
    const px = o[0] * spread;
    const py = o[1] * spread;
    const pz = o[2] * spread;
    const r = o[3];
    const kind = o[4];

    push();
    translate(px, py, pz);
    rotateY(i * 0.52 + sin(t * 0.35 + i) * 0.08);
    rotateX(i * 0.37);

    // Brushed stainless vs dark anodized slate facets
    if (kind === 0) {
      fill(0.82, 0.85, 0.89);
    } else {
      fill(0.32, 0.36, 0.41);
    }
    box(r * 1.15, r * 1.05, r * 0.95);

    rotateZ(0.785);
    rotateX(0.615);
    if (kind === 0) {
      fill(0.72, 0.76, 0.81);
    } else {
      fill(0.45, 0.49, 0.54);
    }
    box(r * 1.08, r * 0.92, r * 1.08);

    // Edge strut collar
    fill(0.18, 0.20, 0.24);
    torus(r * 0.56, 0.022);
    pop();
  }
}""",
    },
    {
        "slug": "prouve-folded-portal-3d",
        "title": "Prouve Folded Portal 3D",
        "description": "Jean Prouve Maison du Peuple inspired rhythmic folded sheet-metal portal frames, sawtooth clerestory trusses, and terracotta-oxide spandrel ribs.",
        "tags": ["prouve", "folded-steel", "portal", "truss", "architecture", "modernist", "3d"],
        "code": """// Prouve Folded Portal 3D - Infinite Library (Sketch 3D)
param("bays", 7, 4, 10);
param("pitch", 0.52, 0.25, 0.85);
param("spin", 0.16, 0.0, 0.5);

function draw(t) {
  rotateX(pitch);
  rotateZ(t * spin + 0.58);

  // Dark asphalt & concrete plinth
  push();
  translate(0, 0, -0.74);
  fill(0.16, 0.18, 0.21);
  box(2.9, 2.2, 0.08);
  pop();

  const nBays = Math.floor(bays);
  const spanX = 2.2;

  // Rhythmic folded sheet-steel portal frames
  for (let i = 0; i < nBays; i++) {
    const u = nBays > 1 ? i / (nBays - 1) - 0.5 : 0;
    const x = u * spanX;

    // Front and rear tapered steel mullions
    for (let side = -1; side <= 1; side += 2) {
      push();
      translate(x, side * 0.72, -0.10);
      rotateX(side * -0.09);
      fill(0.56, 0.61, 0.65);
      box(0.055, 0.11, 1.22);
      pop();

      // Cantilevered canopy fin
      push();
      translate(x, side * 0.92, -0.35);
      rotateX(side * 0.18);
      fill(0.38, 0.43, 0.47);
      box(0.04, 0.34, 0.045);
      pop();
    }

    // Folded roof portal beam
    push();
    translate(x, 0, 0.48);
    fill(0.84, 0.87, 0.90);
    box(0.06, 1.48, 0.08);
    pop();

    // Sawtooth clerestory truss ridge
    push();
    translate(x, -0.14, 0.66);
    rotateX(0.52);
    fill(0.75, 0.79, 0.83);
    box(0.045, 0.55, 0.055);
    pop();

    push();
    translate(x, 0.22, 0.66);
    rotateX(-0.52);
    fill(0.65, 0.70, 0.75);
    box(0.045, 0.55, 0.055);
    pop();
  }

  // Longitudinal terracotta-oxide spandrel beams (#A6523E)
  for (let side = -1; side <= 1; side += 2) {
    push();
    translate(0, side * 0.72, 0.42);
    fill(0.651, 0.322, 0.243);
    box(spanX + 0.22, 0.06, 0.09);
    pop();
  }

  // Ridge purlin & skylight spine
  push();
  translate(0, 0.04, 0.82);
  fill(0.88, 0.90, 0.92);
  box(spanX + 0.18, 0.07, 0.07);
  pop();
}""",
    },
]

# -------------------------------------------------------------
# 3. Field Synth Sources (domain: sample)
# -------------------------------------------------------------
SYNTH_ITEMS = [
    {
        "slug": "ppg-wave-sweep-synth",
        "title": "PPG Wave Sweep Synth",
        "description": "PPG Wave 2.2 stepped wavetable synthesizer with dual phase-modulated harmonic banks, wave-scan index sweep, and resonant lowpass filter.",
        "tags": ["ppg", "wavetable", "pm", "filter", "electronic", "stepped", "synth"],
        "params": {"wave": 0.55, "scan": 0.62, "cutoff": 0.68, "detune": 0.38},
        "code": """# PPG Wave Sweep Synth (Field Synth)
param float wave = 0.55 [0.0, 1.0];
param float scan = 0.62 [0.0, 1.0];
param float cutoff = 0.68 [0.1, 1.0];
param float detune = 0.38 [0.0, 1.0];

state float p1 = 0; state float p2 = 0; state float lfo = 0;
state float env = 0; state float pg = 0; state float lp = 0;

if (gate > 0.5 && pg <= 0.5) { env = 1.0; p1 = 0; p2 = 0; }
pg = gate;
if (gate > 0.5) { env = env * 0.99978; } else { env = env * 0.9990; }

lfo = (lfo + 0.35 / sr) % 1.0;
p1 = (p1 + freq / sr) % 1.0;
p2 = (p2 + freq * (1.003 + 0.005 * detune) / sr) % 1.0;

idx = floor(clamp(wave + 0.35 * scan * sin(6.2831853 * lfo), 0.0, 0.99) * 8.0) * 0.28;
w1 = sin(6.2831853 * p1 + (0.4 + idx) * sin(12.5663706 * p1));
w2 = sin(6.2831853 * p2 + 0.5 * sin(18.8495559 * p2));
lp = lp + clamp(0.12 + 0.58 * cutoff * env, 0.08, 0.80) * ((w1 + w2) * 0.45 - lp);
sat = lp / (1.0 + abs(lp * 0.45));
out = clamp(sat * (0.08 + 0.92 * env) * 0.85, -0.92, 0.92);
""",
    },
    {
        "slug": "cimbalom-hammered-synth",
        "title": "Cimbalom Hammered Synth",
        "description": "Hungarian cimbalom hammered dulcimer physical model with felt-mallet transient, dual detuned string banks, and resonant spruce soundboard comb.",
        "tags": ["cimbalom", "dulcimer", "hammered", "strings", "physical", "acoustic", "synth"],
        "params": {"mallet": 0.64, "bright": 0.60, "decay": 0.72, "body": 0.55},
        "code": """# Cimbalom Hammered Synth (Field Synth)
param float mallet = 0.64 [0.1, 1.0];
param float bright = 0.60 [0.1, 1.0];
param float decay = 0.72 [0.2, 0.96];
param float body = 0.55 [0.1, 1.0];

state float p1 = 0; state float p2 = 0;
state float env = 0; state float tr = 0; state float pg = 0; state float lp = 0;

if (gate > 0.5 && pg <= 0.5) { env = 1.0; tr = 1.0; p1 = 0; p2 = 0; }
pg = gate;
if (gate > 0.5) { env = env * (0.99985 - 0.00018 * (1.0 - decay)); } else { env = env * 0.9991; }
tr = tr * 0.986;

p1 = (p1 + freq / sr) % 1.0;
p2 = (p2 + freq * 1.0024 / sr) % 1.0;

s1 = sin(6.2831853 * p1) * 0.75 + sin(6.2831853 * p2) * 0.45 * body;
s2 = sin(12.5663706 * p1) * 0.42 * bright * env + sin(18.8495559 * p1 + 0.3 * tr * mallet) * 0.25 * mallet * tr;
lp = lp + clamp(0.20 + 0.50 * bright * env, 0.14, 0.78) * ((s1 + s2) - lp);
sat = lp / (1.0 + abs(lp * 0.42));
out = clamp(sat * (0.08 + 0.92 * env) * 0.86, -0.92, 0.92);
""",
    },
]

# -------------------------------------------------------------
# 4. Field Effects Sources (domain: sample)
# -------------------------------------------------------------
FX_ITEMS = [
    {
        "slug": "h910-harmonizer-delay-fx",
        "title": "H910 Harmonizer Delay FX",
        "description": "Eventide H910 style pitch-shifting studio delay with dual cross-coupled feedback paths, subtle harmonic detune, and transformer saturation.",
        "tags": ["h910", "harmonizer", "pitch", "delay", "studio", "shimmer", "effect"],
        "params": {"mix": 0.52, "shift": 0.35, "feedback": 0.48, "tone": 0.65},
        "code": """# H910 Harmonizer Delay FX (Field Effect)
param float mix = 0.52 [0.0, 1.0];
param float shift = 0.35 [0.0, 1.0];
param float feedback = 0.48 [0.0, 0.85];
param float tone = 0.65 [0.1, 1.0];

state float buf = 0; state float lp = 0; state float lfo = 0;
state float d1 = 0; state float d2 = 0; state float d3 = 0; state float d4 = 0;

lfo = (lfo + (0.6 + 1.8 * shift) / sr) % 1.0;
mod = sin(6.2831853 * lfo);

# 4-stage cascaded allpass + cross-coupled delay dispersion
x = in + buf * clamp(feedback * 0.65, 0.0, 0.78);
g = 0.45 + 0.25 * shift * mod;
y1 = -g * x + d1; d1 = x + g * y1;
y2 = -g * y1 + d2; d2 = y1 + g * y2;
y3 = -g * y2 + d3; d3 = y2 + g * y3;
y4 = -g * y3 + d4; d4 = y3 + g * y4;

# Transformer saturation & tone damping
lp = lp + clamp(0.15 + 0.70 * tone, 0.1, 0.9) * (y4 - lp);
buf = lp / (1.0 + abs(lp * 0.35));
wet = buf * 0.90;
out = clamp((in * (1.0 - 0.5 * mix) + wet * mix) * 0.55, -0.92, 0.92);
""",
    },
    {
        "slug": "watkins-copicat-multihead-fx",
        "title": "Watkins Copicat Multihead FX",
        "description": "Watkins Copicat three-head magnetic tape loop echo with capstan wow-and-flutter, oxide high-frequency rolloff, and warm tube preamp saturation.",
        "tags": ["copicat", "tape", "echo", "multihead", "flutter", "vintage", "effect"],
        "params": {"mix": 0.55, "flutter": 0.42, "feedback": 0.52, "oxide": 0.60},
        "code": """# Watkins Copicat Multihead FX (Field Effect)
param float mix = 0.55 [0.0, 1.0];
param float flutter = 0.42 [0.0, 1.0];
param float feedback = 0.52 [0.0, 0.85];
param float oxide = 0.60 [0.1, 1.0];

state float tap1 = 0; state float tap2 = 0; state float tap3 = 0;
state float lp = 0; state float lfo1 = 0; state float lfo2 = 0;

lfo1 = (lfo1 + 1.45 / sr) % 1.0;
lfo2 = (lfo2 + 4.10 / sr) % 1.0;
wob = 0.08 * flutter * (sin(6.2831853 * lfo1) + 0.4 * sin(6.2831853 * lfo2));

# 3 staggered tape head taps with oxide damping
fb = tap3 * clamp(feedback * 0.68, 0.0, 0.80);
drive = (in + fb) / (1.0 + abs((in + fb) * 0.45));
c1 = clamp(0.28 + wob, 0.10, 0.65);
c2 = clamp(0.22 - wob, 0.10, 0.65);
tap1 = tap1 + c1 * (drive - tap1);
tap2 = tap2 + c2 * (tap1 - tap2);
tap3 = tap3 + 0.25 * (tap2 - tap3);

# Oxide high-frequency rolloff
rawWet = (tap1 * 0.45 + tap2 * 0.35 + tap3 * 0.30);
lp = lp + clamp(0.16 + 0.65 * oxide, 0.12, 0.85) * (rawWet - lp);
out = clamp((in * (1.0 - 0.45 * mix) + lp * mix) * 0.52, -0.92, 0.92);
""",
    },
]

# -------------------------------------------------------------
# 5. Field Pixel + WebGL Embeds (domain: pixel)
# -------------------------------------------------------------
PIXEL_ITEMS = [
    {
        "slug": "cherenkov-phase-cone",
        "title": "Cherenkov Phase Cone",
        "description": "Cherenkov radiation Mach shockwave cone in deep reactor water with electric cobalt-cyan phase rings and dispersive harmonic ripples.",
        "embed_desc": "Audio-reactive WebGL Cherenkov radiation Mach cone in deep reactor water.",
        "tags": ["cherenkov", "shockwave", "optics", "cobalt", "radiation", "physics", "pixel"],
        "params": {"velocity": 1.6, "rings": 14.0, "glow": 0.85},
        "code": """# Cherenkov Phase Cone (Field Pixel)
param float velocity = 1.6 [1.05, 2.5];
param float rings = 14.0 [6.0, 28.0];
param float glow = 0.85 [0.2, 1.0];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5) * 2.0;
# Rotate cone axis slightly for dynamic composition
ca = cos(0.35); sa = sin(0.35);
q = vec2(p.x * ca - p.y * sa, p.x * sa + p.y * ca);
head = vec2(0.0, 0.55 - 0.18 * sin(t * 0.4));
d = q - head;

# Mach angle condition inside trailing cone (d.y < 0)
coneDist = abs(d.x) - max(0.0, -d.y) / sqrt(max(0.05, velocity * velocity - 1.0));
shock = exp(-abs(coneDist) * 18.0) * smoothstep(0.08, -0.05, d.y);
inside = smoothstep(0.06, -0.04, coneDist) * smoothstep(0.04, -0.08, d.y);

# Dispersive Cherenkov phase wavefronts
wave = 0.5 + 0.5 * cos((length(d) * rings - d.y * rings * 0.6) - t * 2.6);
core = exp(-length(d) * 5.2);

abyss = vec3(0.016, 0.039, 0.071);
deepBlue = vec3(0.031, 0.184, 0.369);
cobalt = vec3(0.0, 0.659, 1.0);
cyan = vec3(0.220, 0.910, 1.0);

rgb = mix(abyss, deepBlue, inside * 0.85);
rgb += cobalt * (shock * 0.85 + inside * pow(wave, 2.0) * 0.55) * glow;
rgb += cyan * (core * 0.95 + shock * pow(wave, 3.0) * 0.65) * glow;
col = clamp(rgb, 0.0, 1.0);
""",
        "glsl_frag": """precision highp float;
varying vec2 v_uv;
uniform float t;
uniform vec2 u_res;
uniform float audio_bass;
uniform float audio_mid;
uniform float audio_high;

void main() {
  float aspect = u_res.x / max(u_res.y, 1.0);
  vec2 p = vec2((v_uv.x - 0.5) * aspect, v_uv.y - 0.5) * 2.0;
  float ca = cos(0.35 + audio_mid * 0.18);
  float sa = sin(0.35 + audio_mid * 0.18);
  vec2 q = vec2(p.x * ca - p.y * sa, p.x * sa + p.y * ca);
  vec2 head = vec2(0.0, 0.55 - 0.18 * sin(t * 0.4));
  vec2 d = q - head;

  float vel = 1.6 + audio_bass * 0.65;
  float coneDist = abs(d.x) - max(0.0, -d.y) / sqrt(max(0.05, vel * vel - 1.0));
  float shock = exp(-abs(coneDist) * 18.0) * smoothstep(0.08, -0.05, d.y);
  float inside = smoothstep(0.06, -0.04, coneDist) * smoothstep(0.04, -0.08, d.y);

  float rings = 14.0 + audio_high * 6.0;
  float wave = 0.5 + 0.5 * cos((length(d) * rings - d.y * rings * 0.6) - t * 2.6);
  float core = exp(-length(d) * 5.2);

  vec3 abyss = vec3(0.016, 0.039, 0.071);
  vec3 deepBlue = vec3(0.031, 0.184, 0.369);
  vec3 cobalt = vec3(0.0, 0.659, 1.0);
  vec3 cyan = vec3(0.220, 0.910, 1.0);

  vec3 rgb = mix(abyss, deepBlue, inside * 0.85);
  rgb += cobalt * (shock * 0.85 + inside * pow(wave, 2.0) * 0.55) * (0.85 + 0.35 * audio_bass);
  rgb += cyan * (core * 0.95 + shock * pow(wave, 3.0) * 0.65) * (0.85 + 0.4 * audio_high);
  gl_FragColor = vec4(clamp(rgb, 0.0, 1.0), 1.0);
}""",
    },
    {
        "slug": "ammann-beenker-quasicrystal",
        "title": "Ammann-Beenker Quasicrystal",
        "description": "Ammann-Beenker 8-fold octagonal quasicrystal cut-and-project interference field with warm amber-gold ridges over deep obsidian.",
        "embed_desc": "Audio-reactive WebGL Ammann-Beenker 8-fold octagonal quasicrystal lattice.",
        "tags": ["ammann-beenker", "quasicrystal", "octagonal", "aperiodic", "amber", "lattice", "pixel"],
        "params": {"freq": 26.0, "sharpness": 4.2, "drift": 0.45},
        "code": """# Ammann-Beenker Quasicrystal (Field Pixel)
param float freq = 26.0 [10.0, 48.0];
param float sharpness = 4.2 [1.5, 8.0];
param float drift = 0.45 [0.0, 1.0];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5) * freq;
ph = t * drift * 0.55;

# 4-wave 8-fold octagonal superposition (0, 45, 90, 135 deg)
w0 = cos(p.x + ph);
w1 = cos((p.x + p.y) * 0.70710678 - ph * 0.7);
w2 = cos(p.y + ph * 0.5);
w3 = cos((-p.x + p.y) * 0.70710678 + ph * 0.8);

field = (w0 + w1 + w2 + w3) * 0.25;
ridge = exp(-abs(field) * sharpness);
cell = 0.5 + 0.5 * field;

obsidian = vec3(0.051, 0.063, 0.090);
slate = vec3(0.137, 0.169, 0.220);
amber = vec3(0.910, 0.659, 0.220);
ivory = vec3(0.957, 0.875, 0.714);

rgb = mix(obsidian, slate, smoothstep(0.25, 0.85, cell));
rgb = mix(rgb, amber, smoothstep(0.25, 0.88, ridge));
rgb += ivory * pow(ridge, 3.0) * 0.55;
col = clamp(rgb, 0.0, 1.0);
""",
        "glsl_frag": """precision highp float;
varying vec2 v_uv;
uniform float t;
uniform vec2 u_res;
uniform float audio_bass;
uniform float audio_mid;
uniform float audio_high;

void main() {
  float aspect = u_res.x / max(u_res.y, 1.0);
  float f = 26.0 + audio_bass * 6.0;
  vec2 p = vec2((v_uv.x - 0.5) * aspect, v_uv.y - 0.5) * f;
  float ph = t * 0.25 + audio_mid * 0.6;

  float w0 = cos(p.x + ph);
  float w1 = cos((p.x + p.y) * 0.70710678 - ph * 0.7);
  float w2 = cos(p.y + ph * 0.5);
  float w3 = cos((-p.x + p.y) * 0.70710678 + ph * 0.8);

  float field = (w0 + w1 + w2 + w3) * 0.25;
  float sharp = 3.5 + audio_high * 2.5;
  float ridge = exp(-abs(field) * sharp);
  float cell = 0.5 + 0.5 * field;

  vec3 obsidian = vec3(0.051, 0.063, 0.090);
  vec3 slate = vec3(0.137, 0.169, 0.220);
  vec3 amber = vec3(0.910, 0.659, 0.220);
  vec3 ivory = vec3(0.957, 0.875, 0.714);

  vec3 rgb = mix(obsidian, slate, smoothstep(0.25, 0.85, cell));
  rgb = mix(rgb, amber, smoothstep(0.25, 0.88, ridge));
  rgb += ivory * pow(ridge, 3.0) * (0.55 + 0.3 * audio_high);
  gl_FragColor = vec4(clamp(rgb, 0.0, 1.0), 1.0);
}""",
    },
]


def make_embed_html(it):
    # Minimal shell with vsSource/fsSource that gen_embeds.py will wrap with canonical head & controls
    return f"""<!DOCTYPE html>
<html lang="en">
<head>
  <meta charset="UTF-8">
  <title>{it['title']} | Infinite</title>
</head>
<body>
  <main>
    <canvas id="gl"></canvas>
  </main>
  <script>
    const canvas = document.getElementById("gl") || document.getElementById("c");
    const gl = canvas.getContext("webgl") || canvas.getContext("experimental-webgl");
    const vsSource = `attribute vec2 position; varying vec2 v_uv; void main() {{ v_uv = position * 0.5 + 0.5; gl_Position = vec4(position, 0.0, 1.0); }}`;
    const fsSource = `{it['glsl_frag']}`;
    function compile(type, src) {{
      const s = gl.createShader(type);
      gl.shaderSource(s, src);
      gl.compileShader(s);
      return s;
    }}
    const prog = gl.createProgram();
    gl.attachShader(prog, compile(gl.VERTEX_SHADER, vsSource));
    gl.attachShader(prog, compile(gl.FRAGMENT_SHADER, fsSource));
    gl.linkProgram(prog);
    gl.useProgram(prog);
    const buf = gl.createBuffer();
    gl.bindBuffer(gl.ARRAY_BUFFER, buf);
    gl.bufferData(gl.ARRAY_BUFFER, new Float32Array([-1,-1, 1,-1, -1,1, -1,1, 1,-1, 1,1]), gl.STATIC_DRAW);
    const loc = gl.getAttribLocation(prog, "position");
    gl.enableVertexAttribArray(loc);
    gl.vertexAttribPointer(loc, 2, gl.FLOAT, false, 0, 0);
    let actx = null, analyser = null, freqData = null, audioOn = false;
    const btn = document.getElementById("btn-audio");
    if (btn) {{
      btn.addEventListener("click", async () => {{
        if (!audioOn) {{
          try {{
            const stream = await navigator.mediaDevices.getUserMedia({{ audio: true }});
            actx = new (window.AudioContext || window.webkitAudioContext)();
            const src = actx.createMediaStreamSource(stream);
            analyser = actx.createAnalyser();
            analyser.fftSize = 256;
            src.connect(analyser);
            freqData = new Uint8Array(analyser.frequencyBinCount);
            audioOn = true;
            btn.classList.add("on");
          }} catch (e) {{}}
        }} else {{
          audioOn = false;
          btn.classList.remove("on");
        }}
      }});
    }}
    const uT = gl.getUniformLocation(prog, "t");
    const uRes = gl.getUniformLocation(prog, "u_res");
    const uBass = gl.getUniformLocation(prog, "audio_bass");
    const uMid = gl.getUniformLocation(prog, "audio_mid");
    const uHigh = gl.getUniformLocation(prog, "audio_high");
    function resize() {{
      const dpr = Math.min(window.devicePixelRatio || 1, 2);
      canvas.width = Math.floor(window.innerWidth * dpr);
      canvas.height = Math.floor(window.innerHeight * dpr);
      gl.viewport(0, 0, canvas.width, canvas.height);
    }}
    window.addEventListener("resize", resize);
    resize();
    const t0 = performance.now();
    function frame() {{
      const t = (performance.now() - t0) * 0.001;
      let b = 0, m = 0, h = 0;
      if (audioOn && analyser) {{
        analyser.getByteFrequencyData(freqData);
        for (let i = 0; i < 6; i++) b += freqData[i];
        for (let i = 6; i < 28; i++) m += freqData[i];
        for (let i = 28; i < 64; i++) h += freqData[i];
        b /= 6 * 255; m /= 22 * 255; h /= 36 * 255;
      }}
      gl.uniform1f(uT, t);
      gl.uniform2f(uRes, canvas.width, canvas.height);
      gl.uniform1f(uBass, b);
      gl.uniform1f(uMid, m);
      gl.uniform1f(uHigh, h);
      gl.drawArrays(gl.TRIANGLES, 0, 6);
      requestAnimationFrame(frame);
    }}
    requestAnimationFrame(frame);
  </script>
</body>
</html>
"""


def main():
    failed = False
    report = []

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

        frame_png = os.path.join(TMP_DIR, f"{slug}_frame.png")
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
  id sk3d
  pos 0 0
  s code {escaped}
end
node 2 3D Render 3D
  id ren
  pos 400 0
  f width 1080
  f height 1080
  c bg 0.085 0.105 0.135
end
node 3 Utility Output
  id out
  pos 800 0
end
geo ren 0 sk3d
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

        frame_png = os.path.join(TMP_DIR, f"{slug}_frame.png")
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
                "domain": "sample"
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
end
node 2 Synths Field Synth
  id synth
  pos 360 1024
  s code {escaped}
end
node 3 Utility Audio Out
  id audout
  pos 720 1024
end
node 4 Source Shape
  id vis
  pos 0 0
  f width 1080
  f height 1080
  i shapeType 1
  f sizeX 0.35
  f sizeY 0.35
end
node 5 Utility Audio Analyze
  id analyze
  pos 360 0
end
node 6 Utility Output
  id out
  pos 720 0
end
note synth 0 notes
aud audout 0 synth
aud analyze 0 synth
mod vis sizeX analyze 0 0 0.28 0.35
mod vis sizeY analyze 0 0 0.28 0.35
cable out 0 vis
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

        aud_json = os.path.join(TMP_DIR, f"{slug}_aud.json")
        a_proc = subprocess.run(CMD + ["audio", inf_file, aud_json], capture_output=True, text=True)
        if '"ok":true' not in a_proc.stdout or not os.path.exists(aud_json):
            print(f"FAIL audio: {slug}\n{a_proc.stdout}\n{a_proc.stderr}")
            failed = True
            continue

        ad = json.load(open(aud_json))
        lufs = ad.get("integrated_lufs", -99.0)
        peak = ad.get("sample_peak_dbfs", 0.0)
        silence = ad.get("silence_ratio", 1.0)
        if silence > 0.0 or not (-26.0 <= lufs <= -8.0) or peak >= -0.5:
            print(f"FAIL audio gate: {slug}: lufs={lufs:.2f}, peak={peak:.2f}, silence={silence}")
            failed = True
            continue

        frame_png = os.path.join(TMP_DIR, f"{slug}_frame.png")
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
                "domain": "sample"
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
  i note0 45
  i note1 48
  i note2 52
  i note3 55
  i note4 57
  i note5 55
  i note6 52
  i note7 48
  i note8 45
  i note9 52
  i note10 55
  i note11 60
  i note12 55
  i note13 52
  i note14 48
  i note15 45
end
node 2 Synths Analog
  id osc
  pos 300 1024
end
node 3 AudioEffects Field Effect
  id fx
  pos 600 1024
  s code {escaped}
end
node 4 Utility Audio Out
  id audout
  pos 900 1024
end
node 5 Source Shape
  id vis
  pos 0 0
  f width 1080
  f height 1080
  i shapeType 2
  f sizeX 0.35
  f sizeY 0.35
end
node 6 Utility Audio Analyze
  id analyze
  pos 360 0
end
node 7 Utility Output
  id out
  pos 720 0
end
note osc 0 notes
aud fx 0 osc
aud audout 0 fx
aud analyze 0 fx
mod vis sizeX analyze 0 0 0.28 0.35
mod vis sizeY analyze 0 0 0.28 0.35
cable out 0 vis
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

        aud_json = os.path.join(TMP_DIR, f"{slug}_aud.json")
        a_proc = subprocess.run(CMD + ["audio", inf_file, aud_json], capture_output=True, text=True)
        if '"ok":true' not in a_proc.stdout or not os.path.exists(aud_json):
            print(f"FAIL audio: {slug}\n{a_proc.stdout}\n{a_proc.stderr}")
            failed = True
            continue

        ad = json.load(open(aud_json))
        lufs = ad.get("integrated_lufs", -99.0)
        peak = ad.get("sample_peak_dbfs", 0.0)
        silence = ad.get("silence_ratio", 1.0)
        if silence > 0.0 or not (-26.0 <= lufs <= -8.0) or peak >= -0.5:
            print(f"FAIL audio gate: {slug}: lufs={lufs:.2f}, peak={peak:.2f}, silence={silence}")
            failed = True
            continue

        frame_png = os.path.join(TMP_DIR, f"{slug}_frame.png")
        subprocess.run(CMD + ["frame", inf_file, "0", frame_png, "--size", "1080x1080"], capture_output=True, text=True)
        im = Image.open(frame_png)
        im.convert("RGB").save(os.path.join(PREVIEWS_DIR, f"{slug}.jpg"), quality=94)
        im.convert("RGB").resize((540, 540), Image.Resampling.LANCZOS).save(os.path.join(THUMBS_DIR, f"{slug}.webp"), "WEBP", quality=85)
        template_preview.render(inf_file, os.path.join(TEMPLATES_DIR, f"{slug}.webp"))
        report.append(f"PASS [Field Effect] {slug}: lufs={lufs:.2f}, peak={peak:.2f}dBFS, silence={silence}")

    # 5. Field Pixel + Embeds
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

        embed_file = os.path.join(EMBEDS_DIR, f"{slug}.html")
        with open(embed_file, "w") as f:
            f.write(make_embed_html(it))

        escaped = it["code"].replace("\\", "\\\\").replace("\n", "\\n")
        inf_content = f"""infinite-patch 1
node 1 Source FieldPixel
  id fp
  pos 0 0
  f width 1080
  f height 1080
  s code {escaped}
end
node 2 Utility Output
  id out
  pos 400 0
end
cable out 0 fp
"""
        test_inf = os.path.join(TMP_DIR, f"{slug}.inf")
        with open(test_inf, "w") as f:
            f.write(inf_content)

        v = subprocess.run(CMD + ["validate", test_inf], capture_output=True, text=True)
        if '"ok":true' not in v.stdout:
            print(f"FAIL validate: {slug}\n{v.stdout}\n{v.stderr}")
            failed = True
            continue

        frame_png = os.path.join(TMP_DIR, f"{slug}_frame.png")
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

    print("\n=== PACK 71 GATE REPORT ===")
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
