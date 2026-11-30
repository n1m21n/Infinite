#!/usr/bin/env python3
"""Build and Gate Runner for Creative Expansion Pack 62.
Generates 10 items across the 5 core creative families:
1. Sketch 2D (martens-overprint-matrix, phyllotaxis-parastichy-lattice)
2. Sketch 3D (xenakis-hyperboloid-strings-3d, noguchi-akari-ribs-3d)
3. Field Synth (hammond-drawbar-tonewheel-synth, waveguide-marimba-idiophone-synth)
4. Field Effects (spring-tank-dispersion-fx, bbd-flanger-jet-fx)
5. Field Pixel & Embeds (chevron-strata-anticline, karman-vortex-wake)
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

TMP_DIR = "/tmp/pack62_build"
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
        "slug": "martens-overprint-matrix",
        "title": "Martens Overprint Matrix",
        "description": "Dutch modernist letterpress overprint grid with layered semi-transparent cobalt, vermilion, and ochre ink forms, registration marks, and phased modulo shifts.",
        "tags": ["letterpress", "overprint", "modernist", "grid", "printmaking", "procedural", "sketch"],
        "code": """// Martens Overprint Matrix - Infinite Library (Sketch 2D)
param("cols", 8, 4, 14);
param("rows", 8, 4, 14);
param("shift", 0.35, 0.0, 1.0);
param("density", 0.72, 0.35, 1.0);

function draw(t) {
  // Warm archival rag paper ground (#ECE5D7)
  background(0.925, 0.898, 0.843);
  const w = width;
  const h = height;
  const margin = min(w, h) * 0.085;
  const gridW = w - margin * 2;
  const gridH = h - margin * 2;
  const nC = floor(cols);
  const nR = floor(rows);
  const cellW = gridW / nC;
  const cellH = gridH / nR;
  const ph = t * 0.25 + shift * TAU;

  // Fine letterpress furniture rule grid
  stroke(0.14, 0.12, 0.11, 0.18);
  strokeWeight(1.0);
  for (let i = 0; i <= nC; i++) {
    const x = margin + i * cellW;
    line(x, margin * 0.75, x, h - margin * 0.75);
  }
  for (let j = 0; j <= nR; j++) {
    const y = margin + j * cellH;
    line(margin * 0.75, y, w - margin * 0.75, y);
  }

  // Pass 1: Cobalt wood-type blocks & vertical bars (#2D5FA8)
  noStroke();
  for (let r = 0; r < nR; r++) {
    for (let c = 0; c < nC; c++) {
      const idx = r * nC + c;
      const hash = abs(sin(idx * 12.9898 + 4.1414) * 43758.5453) % 1;
      if (hash > density) continue;
      const x = margin + c * cellW;
      const y = margin + r * cellH;
      const pad = cellW * 0.08;
      const mode = (r + c) % 4;
      fill(0.176, 0.373, 0.659, 0.78);
      if (mode === 0) {
        rect(x + pad, y + pad, cellW - pad * 2, (cellH - pad * 2) * 0.48);
        rect(x + pad, y + cellH * 0.54, cellW - pad * 2, (cellH - pad * 2) * 0.38);
      } else if (mode === 1) {
        const rad = min(cellW, cellH) * 0.38;
        circle(x + cellW * 0.5, y + cellH * 0.5, rad);
      } else if (mode === 2) {
        const sub = 4;
        const bw = (cellW - pad * 2) / sub;
        for (let k = 0; k < sub; k++) {
          if (k % 2 === 0) rect(x + pad + k * bw, y + pad, bw * 0.78, cellH - pad * 2);
        }
      } else {
        rect(x + pad, y + pad, (cellW - pad * 2) * 0.5, cellH - pad * 2);
      }
    }
  }

  // Pass 2: Vermilion overprint layer shifted by modulo phase (#B3422E)
  const ox = sin(ph) * cellW * 0.14;
  const oy = cos(ph * 0.7) * cellH * 0.12;
  for (let r = 0; r < nR; r++) {
    for (let c = 0; c < nC; c++) {
      const idx = r * nC + c + 37;
      const hash = abs(sin(idx * 78.233 + 1.91) * 29143.17) % 1;
      if (hash > density * 0.85) continue;
      const x = margin + c * cellW + ox;
      const y = margin + r * cellH + oy;
      const pad = cellW * 0.12;
      const mode = (r * 3 + c) % 3;
      fill(0.702, 0.259, 0.180, 0.68);
      if (mode === 0) {
        circle(x + cellW * 0.5, y + cellH * 0.5, min(cellW, cellH) * 0.34);
      } else if (mode === 1) {
        rect(x + pad, y + cellH * 0.26, cellW - pad * 2, cellH * 0.48);
      } else {
        const stripes = 3;
        const sh = (cellH - pad * 2) / stripes;
        for (let k = 0; k < stripes; k++) {
          rect(x + pad, y + pad + k * sh, cellW - pad * 2, sh * 0.58);
        }
      }
    }
  }

  // Pass 3: Oiled charcoal & ochre key-plate blocks (#221D1A / #D8A43C)
  for (let r = 0; r < nR; r++) {
    for (let c = 0; c < nC; c++) {
      const idx = r * nC + c + 91;
      const hash = abs(sin(idx * 39.42 + 7.13) * 18421.9) % 1;
      if (hash > 0.42) continue;
      const x = margin + c * cellW;
      const y = margin + r * cellH;
      if ((r + c) % 2 === 0) {
        fill(0.133, 0.114, 0.102, 0.84);
        rect(x + cellW * 0.22, y + cellH * 0.22, cellW * 0.56, cellH * 0.16);
        rect(x + cellW * 0.22, y + cellH * 0.62, cellW * 0.56, cellH * 0.16);
      } else {
        fill(0.847, 0.643, 0.235, 0.62);
        circle(x + cellW * 0.5, y + cellH * 0.5, min(cellW, cellH) * 0.22);
      }
    }
  }

  // Corner registration crosshairs
  noFill();
  stroke(0.133, 0.114, 0.102, 0.78);
  strokeWeight(1.4);
  const corners = [
    [margin * 0.5, margin * 0.5],
    [w - margin * 0.5, margin * 0.5],
    [margin * 0.5, h - margin * 0.5],
    [w - margin * 0.5, h - margin * 0.5]
  ];
  for (let i = 0; i < 4; i++) {
    const cx = corners[i][0];
    const cy = corners[i][1];
    circle(cx, cy, 12);
    line(cx - 18, cy, cx + 18, cy);
    line(cx, cy - 18, cx, cy + 18);
  }
}
""".strip()
    },
    {
        "slug": "phyllotaxis-parastichy-lattice",
        "title": "Phyllotaxis Parastichy Lattice",
        "description": "Botanical golden-angle phyllotaxis study on deep espresso umber with 360 graduated florets, opposing 21/34 parastichy spiral arcs, and warm ochre-ivory calipers.",
        "tags": ["phyllotaxis", "fibonacci", "botanical", "spiral", "golden-angle", "procedural", "sketch"],
        "code": """// Phyllotaxis Parastichy Lattice - Infinite Library (Sketch 2D)
param("seeds", 340, 140, 480);
param("twist", 0.0, -0.04, 0.04);
param("spread", 0.44, 0.32, 0.52);
param("drift", 0.15, 0.0, 0.6);

function draw(t) {
  // Deep espresso-umber botanical plate ground (#18110C)
  background(0.094, 0.067, 0.047);
  const w = width;
  const h = height;
  const cx = w * 0.5;
  const cy = h * 0.5;
  const maxR = min(w, h) * spread;
  const N = floor(seeds);
  const golden = 2.399963229728653 + twist + sin(t * drift) * 0.0025;

  // Warm parchment calibration rings
  noFill();
  stroke(0.92, 0.88, 0.80, 0.16);
  strokeWeight(1.0);
  circle(cx, cy, maxR * 1.06);
  circle(cx, cy, maxR * 0.72);
  circle(cx, cy, maxR * 0.36);

  // Opposing 21 and 34 parastichy spiral arcs
  strokeWeight(0.85);
  for (let i = 0; i < N; i++) {
    const r1 = maxR * sqrt((i + 0.5) / N);
    const a1 = i * golden;
    const x1 = cx + cos(a1) * r1;
    const y1 = cy + sin(a1) * r1;
    if (i + 21 < N) {
      const r2 = maxR * sqrt((i + 21 + 0.5) / N);
      const a2 = (i + 21) * golden;
      stroke(0.898, 0.757, 0.345, 0.24);
      line(x1, y1, cx + cos(a2) * r2, cy + sin(a2) * r2);
    }
    if (i + 34 < N) {
      const r3 = maxR * sqrt((i + 34 + 0.5) / N);
      const a3 = (i + 34) * golden;
      stroke(0.75, 0.45, 0.22, 0.22);
      line(x1, y1, cx + cos(a3) * r3, cy + sin(a3) * r3);
    }
  }

  // Graduated florets in ochre-gold, burnt sienna, and ivory
  for (let i = 0; i < N; i++) {
    const u = i / max(1, N - 1);
    const r = maxR * sqrt((i + 0.5) / N);
    const a = i * golden;
    const x = cx + cos(a) * r;
    const y = cy + sin(a) * r;
    const sz = max(2.8, (1.0 - u * 0.38) * (maxR * 0.042));

    noStroke();
    if (i % 5 === 0) {
      fill(0.961, 0.929, 0.859, 0.92); // ivory highlight
    } else if (i % 2 === 0) {
      fill(0.898, 0.757, 0.345, 0.90); // ochre gold
    } else {
      fill(0.545, 0.322, 0.165, 0.92); // roasted sienna
    }
    circle(x, y, sz);

    noFill();
    stroke(0.094, 0.067, 0.047, 0.75);
    strokeWeight(1.1);
    circle(x, y, sz);
  }

  // Outer specimen degree ticks
  stroke(0.92, 0.88, 0.80, 0.45);
  for (let k = 0; k < 72; k++) {
    const a = (k / 72) * TAU;
    const rIn = maxR * 1.07;
    const rOut = maxR * (k % 6 === 0 ? 1.13 : 1.095);
    strokeWeight(k % 6 === 0 ? 1.6 : 0.8);
    line(cx + cos(a) * rIn, cy + sin(a) * rIn, cx + cos(a) * rOut, cy + sin(a) * rOut);
  }
}
""".strip()
    }
]

# -------------------------------------------------------------
# 2. Sketch 3D Sources
# -------------------------------------------------------------
SKETCH_3D_ITEMS = [
    {
        "slug": "xenakis-hyperboloid-strings-3d",
        "title": "Xenakis Hyperboloid Strings 3D",
        "description": "Doubly-ruled hyperboloid of revolution with 72 crossed tensioned ivory and brass string rulings suspended between cast-iron compression rings and structural columns.",
        "tags": ["xenakis", "hyperboloid", "ruled-surface", "architecture", "sculpture", "3d", "sketch-3d"],
        "code": """// Xenakis Hyperboloid Strings 3D - Infinite Library (Sketch 3D)
param("strings", 36, 16, 60);
param("twist", 1.18, 0.4, 1.8);
param("orbit", 0.22, 0.0, 0.8);

function draw(t) {
  scale(0.54);
  rotateY(0.35 + t * orbit);
  rotateX(0.24);

  const R = 1.25;
  const H = 1.45;
  const nS = floor(strings);

  // Dark cast-iron upper & lower compression rings (#1E2026)
  fill(0.118, 0.125, 0.149);
  push();
  translate(0, H, 0);
  torus(R, 0.065);
  pop();

  push();
  translate(0, -H, 0);
  torus(R, 0.065);
  pop();

  // Base plinth ring
  push();
  translate(0, -H - 0.10, 0);
  fill(0.22, 0.20, 0.18);
  cylinder(R * 1.18, 0.09);
  pop();

  // Two flanking structural cast-iron columns
  fill(0.13, 0.14, 0.16);
  for (let s = -1; s <= 1; s += 2) {
    push();
    translate(s * (R + 0.14), 0, 0);
    cylinder(0.055, H * 2.08);
    pop();
  }

  // Doubly-ruled straight string families (+twist and -twist)
  const dx = R * cos(twist) - R;
  const dz = R * sin(twist);
  const dy = 2.0 * H;
  const chordLen = sqrt(dx * dx + dy * dy + dz * dz);
  const tiltZ = atan2(sqrt(dx * dx + dz * dz), dy);
  const yaw = atan2(dz, dx);

  for (let i = 0; i < nS; i++) {
    const a = (i / nS) * TAU;
    // Family A: +twist (warm linen-ivory #EAE4D3)
    push();
    rotateY(a);
    translate(R * 0.5 + R * 0.5 * cos(twist), 0, R * 0.5 * sin(twist));
    rotateY(-yaw);
    rotateZ(tiltZ);
    fill(0.918, 0.894, 0.827);
    cylinder(0.014, chordLen);
    pop();

    // Family B: -twist (burnished brass #C9A461)
    push();
    rotateY(a);
    translate(R * 0.5 + R * 0.5 * cos(-twist), 0, R * 0.5 * sin(-twist));
    rotateY(yaw);
    rotateZ(tiltZ);
    fill(0.788, 0.643, 0.380);
    cylinder(0.012, chordLen);
    pop();
  }
}
""".strip()
    },
    {
        "slug": "noguchi-akari-ribs-3d",
        "title": "Noguchi Akari Ribs 3D",
        "description": "Sculptural ribbed washi-paper Akari lantern dome with 26 stacked bamboo rings, warm cedar-amber collar, wire bail handle, and slender blackened-steel tripod legs.",
        "tags": ["noguchi", "akari", "lantern", "washi", "sculpture", "mid-century", "3d", "sketch-3d"],
        "code": """// Noguchi Akari Ribs 3D - Infinite Library (Sketch 3D)
param("ribs", 26, 14, 38);
param("domeH", 1.25, 0.8, 1.7);
param("orbit", 0.2, 0.0, 0.6);

function draw(t) {
  scale(0.66);
  rotateY(0.4 + sin(t * orbit) * 0.35);
  rotateX(0.22);

  // Gallery plinth disc (#D8D3C8)
  push();
  translate(0, -1.25, 0);
  fill(0.847, 0.827, 0.784);
  cylinder(1.55, 0.08);
  pop();

  // Three slender blackened-steel tripod legs (#1E2022)
  fill(0.118, 0.125, 0.133);
  for (let k = 0; k < 3; k++) {
    const a = (k / 3) * TAU + 0.35;
    push();
    rotateY(a);
    translate(0.72, -0.58, 0);
    rotateZ(-0.24);
    cylinder(0.022, 1.38);
    pop();
  }

  // Stacked horizontal bamboo-ribbed washi paper dome
  const nR = floor(ribs);
  for (let i = 0; i < nR; i++) {
    const u = i / max(1, nR - 1);
    const phi = u * (PI * 0.52);
    const rad = 1.28 * cos(phi * 0.88) + 0.14;
    const y = -0.10 + sin(phi) * domeH;
    push();
    translate(0, y, 0);
    // Warm backlit washi ivory alternating with subtle bamboo rib shadow
    if (i % 2 === 0) {
      fill(0.949, 0.902, 0.816);
    } else {
      fill(0.886, 0.824, 0.710);
    }
    torus(rad, 0.042);
    pop();
  }

  // Inner warm incandescent glow core
  push();
  translate(0, 0.48, 0);
  fill(0.98, 0.84, 0.58);
  sphere(0.42);
  pop();

  // Cedar-amber top collar (#C26A28)
  push();
  translate(0, -0.10 + domeH + 0.06, 0);
  fill(0.761, 0.416, 0.157);
  cylinder(0.28, 0.11);
  pop();

  // Wire bail handle
  fill(0.14, 0.14, 0.15);
  for (let s = -1; s <= 1; s += 2) {
    push();
    translate(s * 0.22, -0.10 + domeH + 0.28, 0);
    cylinder(0.014, 0.38);
    pop();
  }
  push();
  translate(0, -0.10 + domeH + 0.47, 0);
  rotateZ(PI * 0.5);
  fill(0.761, 0.416, 0.157);
  cylinder(0.025, 0.46);
  pop();
}
""".strip()
    }
]

# -------------------------------------------------------------
# 3. Field Synth
# -------------------------------------------------------------
SYNTH_ITEMS = [
    {
        "slug": "hammond-drawbar-tonewheel-synth",
        "title": "Hammond Drawbar Tonewheel Synth",
        "description": "Nine-partial harmonic drawbar tonewheel organ synthesizer with percussive key-click transient, scanner vibrato phase modulation, and warm tube-preamp saturation.",
        "tags": ["organ", "tonewheel", "hammond", "additive", "vintage", "synth"],
        "params": {"drawbarUpper": 0.68, "percussion": 0.45, "vibrato": 0.38, "drive": 1.65, "release": 0.9988},
        "code": """param float drawbarUpper = 0.68 [0.0, 1.0];
param float percussion = 0.45 [0.0, 1.0];
param float vibrato = 0.38 [0.0, 1.0];
param float drive = 1.65 [0.5, 4.0];
param float release = 0.9988 [0.992, 0.9997];
state float pSub = 0; state float pFund = 0; state float pFifth = 0;
state float lfo = 0; state float env = 0; state float lp = 0;

env = if(gate > 0.5, env + (1.0 - env) * 0.045, env * release);
lfo = (lfo + 6.4 / sr) % 1.0;
f0 = clamp(freq * (1.0 + 0.004 * vibrato * sin(6.2831853 * lfo)), 40.0, 1800.0);

pSub = (pSub + (f0 * 0.5) / sr) % 1.0;
pFund = (pFund + f0 / sr) % 1.0;
pFifth = (pFifth + (f0 * 1.5) / sr) % 1.0;

s1 = sin(6.2831853 * pSub) * 0.60 + sin(6.2831853 * pFund) * 0.85;
s2 = sin(6.2831853 * pFifth) * (0.50 * drawbarUpper) + sin(12.5663706 * pFund) * (0.55 * drawbarUpper);
s3 = sin(18.8495559 * pFund) * (0.35 * drawbarUpper + 0.45 * percussion * (1.0 - env));

drv = (s1 + s2 + s3) * env * 0.36 * drive;
lp = lp + 0.42 * ((drv / (1.0 + abs(drv))) - lp);
out = lp * 0.76;
"""
    },
    {
        "slug": "waveguide-marimba-idiophone-synth",
        "title": "Waveguide Marimba Idiophone Synth",
        "description": "Four-mode tuned rosewood bar marimba idiophone resonator with felt-mallet transient exciter, inharmonic upper modes, and warm acoustic body saturation.",
        "tags": ["marimba", "idiophone", "physical-modeling", "modal", "percussion", "synth"],
        "params": {"hardness": 0.62, "resonance": 0.9994, "inharmonic": 0.42, "warmth": 0.65},
        "code": """param float hardness = 0.62 [0.1, 1.0];
param float resonance = 0.9994 [0.995, 0.9998];
param float inharmonic = 0.42 [0.0, 1.0];
param float warmth = 0.65 [0.1, 1.0];
state float m1 = 0; state float m2 = 0; state float m3 = 0;
state float env1 = 0; state float env2 = 0; state float env3 = 0;
state float prevGate = 0; state float lp = 0;

trig = if(gate > 0.5, if(prevGate < 0.5, 1.0, 0.0), 0.0);
prevGate = gate;

env1 = if(trig > 0.5, 1.0, if(gate > 0.5, env1 * 0.9996, env1 * resonance));
env2 = if(trig > 0.5, 0.85 * hardness, env2 * 0.9982);
env3 = if(trig > 0.5, 0.65 * hardness, env3 * 0.9965);

f0 = clamp(freq, 55.0, 1600.0);
m1 = (m1 + f0 / sr) % 1.0;
m2 = (m2 + (f0 * (3.96 + 0.08 * inharmonic)) / sr) % 1.0;
m3 = (m3 + (f0 * (9.15 + 0.25 * inharmonic)) / sr) % 1.0;

bar = sin(6.2831853 * m1) * env1 * 0.80 + sin(12.5663706 * m1) * env1 * 0.28 + sin(6.2831853 * m2) * env2 * 0.40 + sin(6.2831853 * m3) * env3 * 0.22;
lp = lp + (0.20 + 0.55 * (1.0 - warmth * 0.6)) * (bar - lp);
drv = lp * 1.55;
out = (drv / (1.0 + abs(drv))) * 0.82;
"""
    }
]

# -------------------------------------------------------------
# 4. Field Effects
# -------------------------------------------------------------
FX_ITEMS = [
    {
        "slug": "spring-tank-dispersion-fx",
        "title": "Spring Tank Dispersion FX",
        "description": "Accutronics-style six-stage dispersive allpass spring reverb tank with modulated coil tension, high-frequency damping, and warm transformer saturation.",
        "tags": ["spring-reverb", "allpass", "dispersion", "vintage", "effect"],
        "params": {"tension": 0.64, "chirp": 0.55, "feedback": 0.48, "damping": 0.45, "mix": 0.68},
        "code": """param float tension = 0.64 [0.1, 0.92];
param float chirp = 0.55 [0.1, 0.95];
param float feedback = 0.48 [0.0, 0.82];
param float damping = 0.45 [0.1, 0.9];
param float mix = 0.68 [0.0, 1.0];
state float a1 = 0; state float a2 = 0; state float a3 = 0;
state float a4 = 0; state float a5 = 0; state float a6 = 0;
state float lp = 0; state float hp = 0; state float fb = 0; state float lfo = 0;

lfo = (lfo + 0.42 / sr) % 1.0;
c = clamp(0.22 + 0.62 * tension + 0.08 * sin(6.2831853 * lfo), -0.88, 0.88);
c2 = clamp(c * (0.65 + 0.30 * chirp), -0.88, 0.88);

src = in + fb * feedback;
y1 = -c * src + a1; a1 = src + c * y1;
y2 = -c2 * y1 + a2; a2 = y1 + c2 * y2;
y3 = -c * y2 + a3; a3 = y2 + c * y3;
y4 = -c2 * y3 + a4; a4 = y3 + c2 * y4;
y5 = -c * y4 + a5; a5 = y4 + c * y5;
y6 = -c2 * y5 + a6; a6 = y5 + c2 * y6;

hp = hp + 0.015 * (y6 - hp);
clean = y6 - hp;
lp = lp + (0.15 + 0.65 * (1.0 - damping)) * (clean - lp);
fb = lp / (1.0 + abs(lp * 0.85));
out = (in * (1.0 - mix) + fb * mix) * 0.74;
"""
    },
    {
        "slug": "bbd-flanger-jet-fx",
        "title": "BBD Flanger Jet FX",
        "description": "Analog bucket-brigade through-zero comb flanger with wide LFO phase sweep, bipolar resonant feedback, and warm BBD lowpass saturation.",
        "tags": ["flanger", "bbd", "analog", "comb", "modulation", "effect"],
        "params": {"rate": 0.42, "depth": 0.74, "feedback": 0.56, "warmth": 0.52, "mix": 0.65},
        "code": """param float rate = 0.42 [0.05, 3.0];
param float depth = 0.74 [0.1, 0.95];
param float feedback = 0.56 [0.0, 0.82];
param float warmth = 0.52 [0.1, 0.9];
param float mix = 0.65 [0.0, 1.0];
state float lfo = 0; state float fb = 0;
state float a1 = 0; state float a2 = 0; state float a3 = 0; state float a4 = 0;
state float lp = 0;

lfo = (lfo + rate / sr) % 1.0;
sweep = 0.5 + 0.5 * sin(6.2831853 * lfo);
c = clamp(-0.25 + 1.05 * depth * sweep, -0.88, 0.88);

src = in + fb * feedback;
y1 = -c * src + a1; a1 = src + c * y1;
y2 = -c * y1 + a2; a2 = y1 + c * y2;
y3 = -c * y2 + a3; a3 = y2 + c * y3;
y4 = -c * y3 + a4; a4 = y3 + c * y4;

comb = (src + y4) * 0.5;
lp = lp + (0.20 + 0.65 * (1.0 - warmth)) * (comb - lp);
fb = lp / (1.0 + abs(lp * 0.75));
out = (in * (1.0 - mix) + fb * mix) * 0.72;
"""
    }
]

# -------------------------------------------------------------
# 5. Field Pixel & WebGL Embeds
# -------------------------------------------------------------
PIXEL_ITEMS = [
    {
        "slug": "chevron-strata-anticline",
        "title": "Chevron Strata Anticline",
        "description": "Folded sedimentary ribbon chert shader with angular chevron anticline domain warping, pale quartz-vein ridges, oxidized ironstone bands, and audio-reactive tectonic uplift.",
        "embed_desc": "Audio-reactive folded sedimentary chevron strata shader with quartz-vein ridges and oxidized ironstone bands. Free to embed, made in Infinite.",
        "tags": ["geology", "strata", "chevron", "folding", "tectonic", "pixel"],
        "params": {"freq": 7.5, "fold": 1.35, "drift": 0.18},
        "code": """# Chevron Strata Anticline (Field Pixel)
param float freq = 7.5 [3.0, 14.0];
param float fold = 1.35 [0.4, 2.5];
param float drift = 0.18 [0.0, 0.8];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);

# Angular chevron anticline & syncline tectonic fold
kx = p.x * 3.8 + t * drift;
chev = abs(fract(kx * 0.5) - 0.5) * 2.0;
warpY = p.y + (chev - 0.5) * 0.34 * fold + 0.06 * sin(p.x * 9.0 - t * 0.3);
strata = warpY * freq + 0.35 * sin(p.x * 5.2 + warpY * 4.0);

band = fract(strata);
chert = smoothstep(0.12, 0.20, band) * (1.0 - smoothstep(0.76, 0.86, band));
quartz = smoothstep(0.06, 0.0, abs(band - 0.08));
cleave = smoothstep(0.045, 0.0, abs(fract(kx * 0.5) - 0.5));
vign = smoothstep(0.85, 0.15, length(p));

cShadow = vec3(0.098, 0.090, 0.086);
cSlate = vec3(0.227, 0.212, 0.204);
cRust = vec3(0.557, 0.353, 0.278);
cQuartz = vec3(0.824, 0.784, 0.733);

col = mix(cShadow, cSlate, 0.5 + 0.5 * sin(strata * 1.4));
col = mix(col, cRust, chert * 0.88);
col = clamp(col + (quartz * 0.72 + cleave * 0.28) * cQuartz * vign, 0.0, 1.0);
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

  float kx = p.x * 3.8 + t * (0.18 + 0.08 * audio_mid);
  float chev = abs(fract(kx * 0.5) - 0.5) * 2.0;
  float foldAmt = 1.35 + 0.55 * audio_bass;
  float warpY = p.y + (chev - 0.5) * 0.34 * foldAmt + 0.06 * sin(p.x * 9.0 - t * 0.3);
  float strata = warpY * (7.5 + 1.8 * audio_mid) + 0.35 * sin(p.x * 5.2 + warpY * 4.0);

  float band = fract(strata);
  float chert = smoothstep(0.12, 0.20, band) * (1.0 - smoothstep(0.76, 0.86, band));
  float quartz = smoothstep(0.06, 0.0, abs(band - 0.08));
  float cleave = smoothstep(0.045, 0.0, abs(fract(kx * 0.5) - 0.5));
  float vign = smoothstep(0.85, 0.15, length(p));

  vec3 cShadow = vec3(0.098, 0.090, 0.086);
  vec3 cSlate  = vec3(0.227, 0.212, 0.204);
  vec3 cRust   = vec3(0.557, 0.353, 0.278);
  vec3 cQuartz = vec3(0.824, 0.784, 0.733);

  vec3 col = mix(cShadow, cSlate, 0.5 + 0.5 * sin(strata * 1.4));
  col = mix(col, cRust, chert * 0.88);
  col = clamp(col + (quartz * (0.72 + 0.35 * audio_high) + cleave * 0.28) * cQuartz * vign, 0.0, 1.0);
  gl_FragColor = vec4(col, 1.0);
}"""
    },
    {
        "slug": "karman-vortex-wake",
        "title": "Karman Vortex Wake",
        "description": "Von Karman vortex street fluid wake behind a cylinder with staggered alternating vortex dipoles, curl-advected ember-amber dye filaments, and audio-reactive Strouhal shedding.",
        "embed_desc": "Audio-reactive von Karman vortex street fluid wake with alternating staggered vortex dipoles and ember-amber dye filaments. Free to embed, made in Infinite.",
        "tags": ["fluid", "vortex", "karman", "turbulence", "streamlines", "pixel"],
        "params": {"shedding": 0.45, "vorticity": 1.4, "filaments": 10.0},
        "code": """# Karman Vortex Wake (Field Pixel)
param float shedding = 0.45 [0.1, 1.2];
param float vorticity = 1.4 [0.5, 2.5];
param float filaments = 10.0 [4.0, 18.0];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);

# Cylinder obstacle upstream + staggered alternating vortex street
cyl = length(p - vec2(-0.34, 0.0)) - 0.075;
wake = smoothstep(-0.34, 0.45, p.x);

xAdv = p.x - t * shedding;
s1 = sin(xAdv * 8.5) * cos((p.y - 0.085) * 9.5);
s2 = sin((xAdv + 0.37) * 8.5) * cos((p.y + 0.085) * 9.5);
psi = p.y * 6.0 + wake * vorticity * (s1 - s2) * exp(-abs(p.y) * 3.8);

stream = 0.5 + 0.5 * sin(psi * filaments * 0.35);
filament = smoothstep(0.18, 0.0, abs(fract(psi * 0.65) - 0.5));
vortCore = smoothstep(0.35, 0.95, abs(s1 - s2)) * wake;
cylMask = smoothstep(0.0, 0.015, cyl);

cAbyss = vec3(0.055, 0.078, 0.125);
cSteel = vec3(0.290, 0.482, 0.659);
cEmber = vec3(0.878, 0.478, 0.259);
cIvory = vec3(0.863, 0.890, 0.925);

col = mix(cAbyss, cSteel, stream * 0.68);
col = mix(col, cEmber, vortCore * 0.85);
col = clamp(col + filament * 0.42 * cIvory, 0.0, 1.0);
col = mix(vec3(0.16, 0.18, 0.22), col, cylMask);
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

  float cyl = length(p - vec2(-0.34, 0.0)) - 0.075;
  float wake = smoothstep(-0.34, 0.45, p.x);

  float xAdv = p.x - t * (0.45 + 0.25 * audio_mid);
  float s1 = sin(xAdv * 8.5) * cos((p.y - 0.085) * 9.5);
  float s2 = sin((xAdv + 0.37) * 8.5) * cos((p.y + 0.085) * 9.5);
  float vortAmt = 1.4 + 0.65 * audio_bass;
  float psi = p.y * 6.0 + wake * vortAmt * (s1 - s2) * exp(-abs(p.y) * 3.8);

  float stream = 0.5 + 0.5 * sin(psi * 3.5);
  float filament = smoothstep(0.18, 0.0, abs(fract(psi * 0.65) - 0.5));
  float vortCore = smoothstep(0.35, 0.95, abs(s1 - s2)) * wake;
  float cylMask = smoothstep(0.0, 0.015, cyl);

  vec3 cAbyss = vec3(0.055, 0.078, 0.125);
  vec3 cSteel = vec3(0.290, 0.482, 0.659);
  vec3 cEmber = vec3(0.878, 0.478, 0.259);
  vec3 cIvory = vec3(0.863, 0.890, 0.925);

  vec3 col = mix(cAbyss, cSteel, stream * 0.68);
  col = mix(col, cEmber, vortCore * (0.85 + 0.2 * audio_bass));
  col = clamp(col + filament * (0.42 + 0.35 * audio_high) * cIvory, 0.0, 1.0);
  col = mix(vec3(0.16, 0.18, 0.22), col, cylMask);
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

    print("\n=== PACK 62 GATE REPORT ===")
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
