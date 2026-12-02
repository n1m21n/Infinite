#!/usr/bin/env python3
"""Build and Gate Runner for Creative Expansion Pack 65.
Generates 10 items across the 5 core creative families:
1. Sketch 2D (yosegi-asanoha-marquetry, martens-monotype-overprint)
2. Sketch 3D (max-bill-mobius-monolith-3d, penrose-rhombus-vault-3d)
3. Field Synth (serge-wave-multiplier-synth, chua-chaotic-attractor-synth)
4. Field Effects (cassette-azimuth-wow-fx, schroeder-allpass-diffusion-fx)
5. Field Pixel & Embeds (liesegang-sandstone-rings, belousov-turing-morphogenesis)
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
    "/Users/namansoni/Infinite/worktrees/hunt/build-dev/Infinite.app/Contents/MacOS/Infinite",
    "/Users/namansoni/Infinite/repo/build/Infinite.app/Contents/MacOS/Infinite",
    os.path.expanduser("~/.local/bin/Infinite"),
]
BIN = next((b for b in CANDIDATE_BINS if os.path.exists(b)), CANDIDATE_BINS[0])
CMD = [BIN, "--cli"] if "Infinite.app" in BIN else [BIN]

LIB_DIR = os.path.join(ROOT, "website", "assets", "library")
SKETCH_DIR = os.path.join(LIB_DIR, "sketch")
PIXEL_DIR = os.path.join(LIB_DIR, "pixel")
PREVIEWS_DIR = os.path.join(LIB_DIR, "previews")
THUMBS_DIR = os.path.join(LIB_DIR, "thumbs")
TEMPLATES_DIR = os.path.join(ROOT, "website", "assets", "templates")
EMBEDS_DIR = os.path.join(ROOT, "website", "embeds")

TMP_DIR = "/tmp/pack65_build"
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
        "slug": "yosegi-asanoha-marquetry",
        "title": "Yosegi Asanoha Marquetry",
        "description": "Hakone Yosegi-zaiku geometric wood marquetry plate combining hexagonal Asanoha star-lattice facets, natural timber grain, and Ichimatsu border bands.",
        "tags": ["yosegi", "marquetry", "asanoha", "woodcraft", "geometric", "procedural", "sketch"],
        "code": """// Yosegi Asanoha Marquetry - Infinite Library (Sketch 2D)
param("cols", 6, 4, 10);
param("grain", 0.55, 0.0, 1.0);
param("shimmer", 0.35, 0.0, 1.0);
param("border", 0.85, 0.4, 1.0);

function draw(t) {
  // Aged Katsura / dark walnut ground (#22140c)
  background(0.133, 0.078, 0.047);
  const w = width;
  const h = height;
  const margin = w * 0.095;
  const innerW = w - margin * 2;
  const innerH = h - margin * 2;

  // Natural Hakone timber palette (spindle, boxwood, camphor, walnut, cedar)
  const woods = [
    [0.949, 0.898, 0.776], // Spindle (cream)
    [0.843, 0.706, 0.416], // Boxwood (ochre)
    [0.490, 0.290, 0.157], // Camphor (amber brown)
    [0.231, 0.145, 0.086], // Walnut (deep umber)
    [0.647, 0.325, 0.212]  // Chinese cedar (warm sienna)
  ];

  // Outer Ichimatsu checkerboard marquetry frame
  const step = w / 28;
  noStroke();
  for (let i = 0; i < 28; i++) {
    for (let j = 0; j < 28; j++) {
      if (i >= 2 && i <= 25 && j >= 2 && j <= 25) continue;
      const alt = (i + j) % 2;
      const c = alt === 0 ? woods[1] : woods[3];
      fill(c[0], c[1], c[2], 0.92 * border);
      rect(i * step, j * step, step + 0.5, step + 0.5);
    }
  }

  // Brass / gold mitered inner frame rule
  noFill();
  stroke(0.843, 0.706, 0.416, 0.85);
  strokeWeight(2.4);
  rect(margin - 6, margin - 6, innerW + 12, innerH + 12);

  // Hexagonal Asanoha (hemp leaf) star-facet tessellation
  const nCols = floor(cols);
  const hexR = (innerW / nCols) * 0.56;
  const dx = hexR * 1.73205;
  const dy = hexR * 1.5;
  const rows = ceil(innerH / dy) + 1;
  const startX = margin + hexR * 0.55;
  const startY = margin + hexR * 0.65;

  for (let r = 0; r < rows; r++) {
    for (let c = 0; c <= nCols; c++) {
      const cx = startX + c * dx + (r % 2 === 1 ? dx * 0.5 : 0);
      const cy = startY + r * dy;
      if (cx < margin - hexR * 0.2 || cx > w - margin + hexR * 0.2) continue;
      if (cy < margin - hexR * 0.2 || cy > h - margin + hexR * 0.2) continue;

      const phase = sin(t * 0.7 + c * 0.8 + r * 0.6) * shimmer;
      // Six diamond kites divided into 12 beveled wood-grain triangles
      for (let k = 0; k < 6; k++) {
        const a0 = (k * TAU) / 6 - PI / 6;
        const a1 = ((k + 1) * TAU) / 6 - PI / 6;
        const am = (a0 + a1) * 0.5;

        const vx0 = cx + cos(a0) * hexR;
        const vy0 = cy + sin(a0) * hexR;
        const vx1 = cx + cos(a1) * hexR;
        const vy1 = cy + sin(a1) * hexR;
        const mx = cx + cos(am) * hexR * 0.52;
        const my = cy + sin(am) * hexR * 0.52;

        // 3 facets per kite: left inner, right inner, outer chevron
        const wIdxA = (k + c + r) % 3;
        const wIdxB = (k + 2 + r) % 5;
        const colA = woods[wIdxA];
        const colB = woods[wIdxB];
        const colC = woods[(k + c * 2) % 4];
        const lift = 0.04 * phase * cos(a0 + t * 0.4);

        noStroke();
        const cl = (v) => max(0, min(1, v));
        fill(cl(colA[0] + lift), cl(colA[1] + lift), cl(colA[2] + lift));
        beginShape();
        vertex(cx, cy);
        vertex(vx0, vy0);
        vertex(mx, my);
        endShape(CLOSE);

        fill(cl(colB[0] - lift), cl(colB[1] - lift), cl(colB[2] - lift));
        beginShape();
        vertex(cx, cy);
        vertex(mx, my);
        vertex(vx1, vy1);
        endShape(CLOSE);

        fill(colC[0], colC[1], colC[2], 0.96);
        beginShape();
        vertex(vx0, vy0);
        vertex(vx1, vy1);
        vertex(mx, my);
        endShape(CLOSE);

        // Fine wood-joinery seam
        stroke(0.11, 0.06, 0.03, 0.72);
        strokeWeight(1.1);
        line(cx, cy, vx0, vy0);
        line(vx0, vy0, mx, my);
        line(vx1, vy1, mx, my);
      }
    }
  }

  // Subtle Zuku wood-grain striations across the veneer plane
  strokeWeight(1.0);
  for (let s = 0; s < 90; s++) {
    const gy = margin + (s / 90) * innerH;
    const tone = (s % 5 === 0) ? 0.08 : 0.03;
    stroke(0.95, 0.88, 0.72, tone * grain);
    line(margin, gy, w - margin, gy + sin(s * 0.6) * 2.5);
  }
}""",
    },
    {
        "slug": "martens-monotype-overprint",
        "title": "Martens Monotype Overprint",
        "description": "Letterpress monotype overprint grid inspired by Karel Martens, layering translucent vermilion, cobalt, and ochre ink bars with punched apertures.",
        "tags": ["martens", "letterpress", "overprint", "swiss", "typographic", "grid", "sketch"],
        "code": """// Martens Monotype Overprint - Infinite Library (Sketch 2D)
param("columns", 8, 4, 12);
param("layers", 4, 2, 6);
param("drift", 0.32, 0.0, 1.0);
param("inkAlpha", 0.76, 0.45, 0.95);

function draw(t) {
  // Unbleached archival cotton paper (#f2ede2)
  background(0.949, 0.929, 0.886);
  const w = width;
  const h = height;
  const margin = w * 0.09;
  const gw = w - margin * 2;
  const gh = h - margin * 2;
  const cols = floor(columns);
  const cw = gw / cols;

  // Translucent letterpress ink palette (vermilion, cobalt, ochre, graphite)
  const inks = [
    [0.867, 0.220, 0.133], // Vermilion
    [0.090, 0.282, 0.620], // Cobalt
    [0.910, 0.659, 0.141], // Ochre
    [0.125, 0.133, 0.153]  // Graphite
  ];

  // Subtle typographic baseline hairlines
  stroke(0.78, 0.75, 0.69, 0.55);
  strokeWeight(1.0);
  for (let r = 0; r <= 16; r++) {
    const y = margin + (r / 16) * gh;
    line(margin, y, w - margin, y);
  }

  // Overprinted modular letterpress blocks & punched circles
  noStroke();
  const nLayers = floor(layers);
  for (let l = 0; l < nLayers; l++) {
    const ink = inks[l % inks.length];
    const phase = t * 0.35 * drift + l * 1.15;
    for (let c = 0; c < cols; c++) {
      const seed = sin(c * 12.9898 + l * 78.233) * 43758.5453;
      const frac = seed - floor(seed);
      if (frac < 0.28) continue;

      const x = margin + c * cw + cw * 0.08;
      const bw = cw * 0.84;
      const bh = gh * (0.14 + 0.36 * frac);
      const yOff = ((l * 0.21 + frac * 0.5 + 0.06 * sin(phase + c)) % 0.72) * gh;
      const y = margin + yOff;

      fill(ink[0], ink[1], ink[2], inkAlpha * 0.85);
      rect(x, y, bw, min(bh, h - margin - y));

      // Punched circular aperture / counter-form on alternating cells
      if ((c + l) % 2 === 0) {
        const cx = x + bw * 0.5;
        const cy = y + min(bh, h - margin - y) * 0.5;
        const rad = bw * (0.28 + 0.12 * cos(phase + c * 0.7));
        fill(0.949, 0.929, 0.886, 0.88);
        circle(cx, cy, rad);
        fill(ink[0], ink[1], ink[2], inkAlpha * 0.55);
        circle(cx + rad * 0.25, cy, rad * 0.52);
      }
    }
  }

  // Crisp letterpress registration & colophon bars
  stroke(0.125, 0.133, 0.153, 0.85);
  strokeWeight(1.5);
  const cm = 14;
  line(margin - cm, margin, margin - 4, margin);
  line(margin, margin - cm, margin, margin - 4);
  line(w - margin + 4, h - margin, w - margin + cm, h - margin);
  line(w - margin, h - margin + 4, w - margin, h - margin + cm);

  noStroke();
  for (let i = 0; i < 4; i++) {
    fill(inks[i][0], inks[i][1], inks[i][2], 0.95);
    rect(margin + i * 26, h - margin * 0.55, 20, 8);
  }
}""",
    },
]

# -------------------------------------------------------------
# 2. Sketch 3D Sources
# -------------------------------------------------------------
SKETCH_3D_ITEMS = [
    {
        "slug": "max-bill-mobius-monolith-3d",
        "title": "Max Bill Mobius Monolith 3D",
        "description": "Zurich Concrete Art sculptural continuous twisted Mobius ribbon flanked by stepped architectural limestone and cobalt-blue geometric plinths.",
        "tags": ["max-bill", "concrete-art", "mobius", "sculpture", "swiss", "3d", "sketch"],
        "code": """// Max Bill Mobius Monolith 3D - Infinite Library (Sketch 3D)
param("segments", 72, 36, 120);
param("twist", 1.0, 0.5, 2.0);
param("orbit", 0.22, 0.0, 0.6);

function draw(t) {
  scale(0.68);
  rotateY(0.55 + t * orbit);
  rotateX(0.28);

  // Architectural limestone & graphite plinth
  push();
  translate(0, -1.32, 0);
  fill(0.84, 0.82, 0.78);
  box(2.8, 0.14, 2.8);
  translate(0, 0.11, 0);
  fill(0.16, 0.17, 0.20);
  box(2.2, 0.08, 2.2);
  pop();

  // Four stepped Concrete Art reference columns
  const cols = [
    [-0.92, -0.92, 0.75, [0.12, 0.28, 0.64]],
    [0.92, -0.92, 1.15, [0.85, 0.24, 0.16]],
    [-0.92, 0.92, 0.95, [0.88, 0.86, 0.82]],
    [0.92, 0.92, 0.55, [0.22, 0.24, 0.28]]
  ];
  for (let i = 0; i < 4; i++) {
    const c = cols[i];
    push();
    translate(c[0], -1.2 + c[2] * 0.5, c[1]);
    fill(c[3][0], c[3][1], c[3][2]);
    box(0.16, c[2], 0.16);
    pop();
  }

  // Continuous twisted Mobius ribbon
  const nSeg = floor(segments);
  const R = 1.02;
  for (let i = 0; i < nSeg; i++) {
    const u = (i / nSeg) * TAU;
    const halfTwist = u * 0.5 * twist + t * 0.15;
    push();
    rotateY(u);
    translate(R, 0.15 * sin(u * 2.0), 0);
    rotateZ(halfTwist);
    const shade = 0.78 + 0.18 * cos(u * 2.0);
    fill(shade * 0.96, shade * 0.95, shade * 0.92);
    box(0.46, 0.045, 0.13);
    // Crisp cobalt-blue edge rail
    translate(0.24, 0, 0);
    fill(0.12, 0.30, 0.68);
    box(0.035, 0.055, 0.135);
    pop();
  }
}""",
    },
    {
        "slug": "penrose-rhombus-vault-3d",
        "title": "Penrose Rhombus Vault 3D",
        "description": "Aperiodic five-fold quasi-crystalline vaulted pavilion of faceted rhombic ribs, brass structural nodes, and concentric floor rings.",
        "tags": ["penrose", "quasicrystal", "vault", "pavilion", "architecture", "3d", "sketch"],
        "code": """// Penrose Rhombus Vault 3D - Infinite Library (Sketch 3D)
param("petals", 5, 5, 10);
param("tiers", 4, 2, 6);
param("orbit", 0.18, 0.0, 0.6);

function draw(t) {
  scale(0.64);
  rotateY(0.35 + t * orbit);
  rotateX(0.22);

  // Dark basalt floor & brass inlay ring
  push();
  translate(0, -1.25, 0);
  fill(0.14, 0.15, 0.18);
  cylinder(1.85, 0.12);
  translate(0, 0.07, 0);
  rotateX(PI * 0.5);
  fill(0.78, 0.62, 0.32);
  torus(1.42, 0.02);
  pop();

  const nPetals = floor(petals);
  const nTiers = floor(tiers);

  // Five-fold aperiodic rhombic ribs rising to oculus
  for (let tier = 0; tier < nTiers; tier++) {
    const r0 = 1.42 - tier * 0.28;
    const r1 = r0 - 0.28;
    const y0 = -1.18 + tier * 0.58;
    const y1 = y0 + 0.58;
    const rotOffset = (tier % 2 === 1 ? PI / nPetals : 0);

    for (let k = 0; k < nPetals; k++) {
      const a = rotOffset + (k * TAU) / nPetals;
      const midR = (r0 + r1) * 0.5;
      const midY = (y0 + y1) * 0.5;

      // Primary warm travertine rib
      push();
      rotateY(a);
      translate(midR, midY, 0);
      rotateZ(0.46);
      fill(0.86 - tier * 0.05, 0.80 - tier * 0.05, 0.70 - tier * 0.04);
      box(0.08, 0.72, 0.16);
      pop();

      // Secondary diagonal diamond cross-brace
      push();
      rotateY(a + PI / (nPetals * 2));
      translate(midR * 0.94, midY, 0);
      rotateX(0.35);
      rotateZ(0.38);
      fill(0.24, 0.27, 0.32);
      box(0.05, 0.66, 0.07);
      pop();

      // Brass structural node sphere
      push();
      rotateY(a);
      translate(r1, y1, 0);
      fill(0.82, 0.64, 0.30);
      sphere(0.065);
      pop();
    }
  }

  // Suspended oculus ring at crown
  push();
  translate(0, -1.18 + nTiers * 0.58, 0);
  rotateX(PI * 0.5);
  fill(0.84, 0.68, 0.34);
  torus(0.32, 0.032);
  pop();
}""",
    },
]

# -------------------------------------------------------------
# 3. Field Synth Sources
# -------------------------------------------------------------
SYNTH_ITEMS = [
    {
        "slug": "serge-wave-multiplier-synth",
        "title": "Serge Wave Multiplier Synth",
        "description": "West-Coast Serge VCM-inspired nonlinear oscillator combining a pure sine core, odd/even harmonic wavefolding, full-wave rectification, and slow LFO timbre sweep.",
        "tags": ["serge", "wavefolder", "west-coast", "nonlinear", "harmonic", "synth"],
        "params": {"foldGain": 3.4, "evenBias": 0.42, "sweepHz": 0.35, "warmth": 1.35},
        "code": """# Serge Wave Multiplier Synth (Field Synth)
param float foldGain = 3.4 [1.0, 7.5];
param float evenBias = 0.42 [0.0, 1.0];
param float sweepHz = 0.35 [0.05, 3.0];
param float warmth = 1.35 [0.8, 2.5];

state float p1 = 0; state float pSub = 0; state float lfo = 0;
state float env = 0; state float lp = 0;

f0 = clamp(freq, 45.0, 2200.0);
p1 = (p1 + f0 / sr) % 1.0;
pSub = (pSub + (f0 * 0.5) / sr) % 1.0;
lfo = (lfo + sweepHz / sr) % 1.0;

env = if(gate > 0.5, env + (1.0 - env) * 0.008, env * 0.9988);
mod = 0.65 + 0.35 * sin(6.2831853 * lfo);

core = sin(6.2831853 * p1);
sub = sin(6.2831853 * pSub) * 0.28;

# Middle section: odd-harmonic wavefolder
drive = core * foldGain * mod;
oddFold = sin(drive * 1.5707963);

# Bottom section: cascaded full-wave rectification for even harmonics
rect = abs(core + evenBias * 0.35) - 0.35;
evenFold = sin(rect * 3.1415926 * (1.0 + evenBias));

mixSig = (oddFold * 0.58 + evenFold * 0.32 + sub) * env * warmth;
lp = lp + 0.35 * (mixSig - lp);
out = (lp / (1.0 + abs(lp * 0.85))) * 0.72;
""",
    },
    {
        "slug": "chua-chaotic-attractor-synth",
        "title": "Chua Chaotic Attractor Synth",
        "description": "Cross-coupled nonlinear FM/PM oscillator with soft-clipped feedback self-modulation, sub-harmonic anchor, and resonant lowpass damping.",
        "tags": ["chaotic", "attractor", "fm", "nonlinear", "feedback", "synth"],
        "params": {"chaos": 1.85, "ratio": 1.5, "dampHz": 2600.0, "drive": 1.4},
        "code": """# Chua Chaotic Attractor Synth (Field Synth)
param float chaos = 1.85 [0.2, 3.8];
param float ratio = 1.5 [0.5, 4.0];
param float dampHz = 2600.0 [400.0, 6800.0];
param float drive = 1.4 [0.8, 2.6];

state float pCar = 0; state float pMod = 0; state float pSub = 0;
state float fb = 0; state float lp = 0; state float env = 0;

f0 = clamp(freq, 45.0, 2000.0);
pCar = (pCar + f0 / sr) % 1.0;
pMod = (pMod + min(f0 * ratio, sr * 0.42) / sr) % 1.0;
pSub = (pSub + (f0 * 0.5) / sr) % 1.0;

env = if(gate > 0.5, env + (1.0 - env) * 0.006, env * 0.9986);

modSig = sin(6.2831853 * pMod + fb * chaos * 0.45);
carSig = sin(6.2831853 * pCar + modSig * chaos * 0.55);
fb = carSig / (1.0 + abs(carSig));

raw = (carSig * 0.65 + sin(6.2831853 * pSub) * 0.30) * env * drive;
g = clamp(6.2831853 * dampHz / sr, 0.02, 0.85);
lp = lp + g * (raw - lp);
out = (lp / (1.0 + abs(lp * 0.75))) * 0.70;
""",
    },
]

# -------------------------------------------------------------
# 4. Field Effects Sources
# -------------------------------------------------------------
FX_ITEMS = [
    {
        "slug": "cassette-azimuth-wow-fx",
        "title": "Cassette Azimuth Wow FX",
        "description": "Analog cassette-deck azimuth phase dispersion with dual-capstan wow and flutter modulation, oxide saturation, and warm head-bump.",
        "tags": ["cassette", "tape", "wow", "flutter", "saturation", "effect"],
        "params": {"wowHz": 0.65, "flutterHz": 6.4, "skew": 0.55, "oxide": 1.45},
        "code": """# Cassette Azimuth Wow FX (Field Effect)
param float wowHz = 0.65 [0.1, 2.5];
param float flutterHz = 6.4 [2.0, 14.0];
param float skew = 0.55 [0.0, 1.0];
param float oxide = 1.45 [0.8, 3.0];

state float pWow = 0; state float pFlut = 0;
state float ap1 = 0; state float ap2 = 0;
state float lp = 0; state float bump = 0;

pWow = (pWow + wowHz / sr) % 1.0;
pFlut = (pFlut + flutterHz / sr) % 1.0;

mod = 0.7 * sin(6.2831853 * pWow) + 0.3 * sin(6.2831853 * pFlut);
k = clamp(0.38 + 0.42 * skew * mod, -0.88, 0.88);

sat = (in * oxide) / (1.0 + abs(in * oxide * 0.7));
y1 = -k * sat + ap1; ap1 = sat + k * y1;
y2 = -k * y1 + ap2; ap2 = y1 + k * y2;

# Head-bump low-shelf & high-frequency oxide rolloff
bump = bump + 0.015 * (y2 - bump);
lp = lp + 0.28 * ((y2 + bump * 0.22) - lp);
out = clamp(lp * 0.72, -0.90, 0.90);
""",
    },
    {
        "slug": "schroeder-allpass-diffusion-fx",
        "title": "Schroeder Allpass Diffusion FX",
        "description": "Four-stage cascaded allpass dispersion network with damped high-frequency air absorption and shimmering feedback tail.",
        "tags": ["schroeder", "allpass", "diffusion", "reverb", "dispersion", "effect"],
        "params": {"diffusion": 0.68, "feedback": 0.54, "airHz": 3200.0, "mix": 0.58},
        "code": """# Schroeder Allpass Diffusion FX (Field Effect)
param float diffusion = 0.68 [0.15, 0.90];
param float feedback = 0.54 [0.0, 0.85];
param float airHz = 3200.0 [600.0, 8000.0];
param float mix = 0.58 [0.0, 1.0];

state float a1 = 0; state float a2 = 0; state float a3 = 0; state float a4 = 0;
state float fb = 0; state float lp = 0; state float hp = 0;

src = in + fb * feedback;
g1 = clamp(diffusion * 0.82, -0.88, 0.88);
g2 = clamp(diffusion * 0.94, -0.88, 0.88);
g3 = clamp(diffusion * 0.76, -0.88, 0.88);
g4 = clamp(diffusion * 0.89, -0.88, 0.88);

y1 = -g1 * src + a1; a1 = src + g1 * y1;
y2 = -g2 * y1 + a2; a2 = y1 + g2 * y2;
y3 = -g3 * y2 + a3; a3 = y2 + g3 * y3;
y4 = -g4 * y3 + a4; a4 = y3 + g4 * y4;

gAir = clamp(6.2831853 * airHz / sr, 0.02, 0.85);
lp = lp + gAir * (y4 - lp);
hp = hp + 0.006 * (lp - hp);
tail = lp - hp;
fb = tail / (1.0 + abs(tail * 0.8));

out = clamp((in * (1.0 - mix * 0.45) + fb * mix) * 0.78, -0.90, 0.90);
""",
    },
]

# -------------------------------------------------------------
# 5. Field Pixel & WebGL Embed Sources
# -------------------------------------------------------------
PIXEL_ITEMS = [
    {
        "slug": "liesegang-sandstone-rings",
        "title": "Liesegang Sandstone Rings",
        "description": "Concentric iron-oxide Liesegang precipitation bands etched into domain-warped Aztec sandstone strata with mineral grain.",
        "embed_desc": "Audio-reactive Liesegang sandstone precipitation bands shader.",
        "tags": ["liesegang", "sandstone", "geology", "bands", "mineral", "pixel", "shader"],
        "params": {"density": 14.0, "warp": 0.42, "drift": 0.25},
        "code": """# Liesegang Sandstone Rings (Field Pixel)
param float density = 14.0 [6.0, 28.0];
param float warp = 0.42 [0.05, 1.0];
param float drift = 0.25 [0.0, 1.0];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
wx = sin(p.y * 5.2 + t * drift * 0.6) * 0.14 + cos(p.x * 8.4 - p.y * 3.1) * 0.06;
wy = cos(p.x * 4.8 - t * drift * 0.5) * 0.14 + sin(p.y * 7.6 + p.x * 2.9) * 0.06;
q = p + vec2(wx, wy) * warp;

r = length(q);
rings = sin(r * density * 3.1415926 - t * drift * 1.4 + sin(q.x * 9.0) * 0.8);
band = smoothstep(-0.35, 0.45, rings);
strata = 0.5 + 0.5 * sin(q.y * 28.0 + wx * 12.0);
grain = 0.04 * sin(uv.x * 160.0) * cos(uv.y * 140.0);

umber = vec3(0.275, 0.145, 0.106);
terracotta = vec3(0.725, 0.314, 0.192);
ochre = vec3(0.847, 0.545, 0.357);
sand = vec3(0.910, 0.776, 0.612);

rgb = mix(umber, terracotta, band);
rgb = mix(rgb, ochre, strata * 0.48);
rgb = mix(rgb, sand, pow(band, 3.0) * 0.55) + grain;
vig = 1.0 - 0.34 * dot(uv - 0.5, uv - 0.5);
col = clamp(rgb * vig, 0.0, 1.0);
""",
        "glsl_frag": """precision highp float;
uniform vec2 res;
uniform float t;
uniform float aspect;
uniform float audio_bass;
uniform float audio_mid;
uniform float audio_high;

void main() {
  vec2 uv = gl_FragCoord.xy / res.xy;
  vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
  float warp = 0.42 + audio_bass * 0.45;
  float drift = 0.25 + audio_mid * 0.35;

  float wx = sin(p.y * 5.2 + t * drift * 0.6) * 0.14 + cos(p.x * 8.4 - p.y * 3.1) * 0.06;
  float wy = cos(p.x * 4.8 - t * drift * 0.5) * 0.14 + sin(p.y * 7.6 + p.x * 2.9) * 0.06;
  vec2 q = p + vec2(wx, wy) * warp;

  float r = length(q);
  float density = 14.0 + audio_high * 5.0;
  float rings = sin(r * density * 3.1415926 - t * drift * 1.4 + sin(q.x * 9.0) * 0.8);
  float band = smoothstep(-0.35, 0.45, rings);
  float strata = 0.5 + 0.5 * sin(q.y * 28.0 + wx * 12.0);
  float grain = 0.04 * sin(uv.x * 160.0) * cos(uv.y * 140.0);

  vec3 umber = vec3(0.275, 0.145, 0.106);
  vec3 terracotta = vec3(0.725, 0.314, 0.192);
  vec3 ochre = vec3(0.847, 0.545, 0.357);
  vec3 sand = vec3(0.910, 0.776, 0.612);

  vec3 rgb = mix(umber, terracotta, band);
  rgb = mix(rgb, ochre, strata * 0.48);
  rgb = mix(rgb, sand, pow(band, 3.0) * 0.55) + grain;
  float vig = 1.0 - 0.34 * dot(uv - 0.5, uv - 0.5);
  gl_FragColor = vec4(clamp(rgb * vig, 0.0, 1.0), 1.0);
}"""
    },
    {
        "slug": "belousov-turing-morphogenesis",
        "title": "Belousov Turing Morphogenesis",
        "description": "Multi-scale reaction-diffusion chemical wave interference lobes with crisp indigo and ochre contour fronts.",
        "embed_desc": "Audio-reactive Belousov-Turing chemical wave morphogenesis shader.",
        "tags": ["belousov", "turing", "reaction-diffusion", "morphogenesis", "waves", "pixel", "shader"],
        "params": {"scale": 7.5, "contrast": 5.5, "speed": 0.45},
        "code": """# Belousov Turing Morphogenesis (Field Pixel)
param float scale = 7.5 [3.0, 14.0];
param float contrast = 5.5 [2.0, 12.0];
param float speed = 0.45 [0.05, 1.5];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5) * scale;
ph = t * speed;

w1 = sin(p.x * 1.3 + cos(p.y * 1.1 + ph));
w2 = cos(p.y * 1.5 - sin(p.x * 1.2 - ph * 0.8));
w3 = sin((p.x + p.y) * 0.95 + ph * 0.6);
w4 = cos((p.x - p.y) * 1.15 - ph * 0.5);

field = (w1 + w2 + 0.7 * w3 + 0.6 * w4) * 0.32;
front = exp(-abs(field) * contrast);
lobe = smoothstep(-0.25, 0.35, field);

indigo = vec3(0.059, 0.110, 0.243);
cobalt = vec3(0.145, 0.310, 0.569);
ochre = vec3(0.878, 0.647, 0.243);
ivory = vec3(0.953, 0.922, 0.847);

rgb = mix(indigo, cobalt, lobe);
rgb = mix(rgb, ochre, front * 0.82);
rgb = mix(rgb, ivory, pow(front, 2.4) * 0.9);
vig = 1.0 - 0.28 * dot(uv - 0.5, uv - 0.5);
col = clamp(rgb * vig, 0.0, 1.0);
""",
        "glsl_frag": """precision highp float;
uniform vec2 res;
uniform float t;
uniform float aspect;
uniform float audio_bass;
uniform float audio_mid;
uniform float audio_high;

void main() {
  vec2 uv = gl_FragCoord.xy / res.xy;
  float scale = 7.5 + audio_bass * 2.5;
  vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5) * scale;
  float ph = t * (0.45 + audio_mid * 0.4);

  float w1 = sin(p.x * 1.3 + cos(p.y * 1.1 + ph));
  float w2 = cos(p.y * 1.5 - sin(p.x * 1.2 - ph * 0.8));
  float w3 = sin((p.x + p.y) * 0.95 + ph * 0.6);
  float w4 = cos((p.x - p.y) * 1.15 - ph * 0.5);

  float field = (w1 + w2 + 0.7 * w3 + 0.6 * w4) * 0.32;
  float contrast = 5.5 + audio_high * 4.0;
  float front = exp(-abs(field) * contrast);
  float lobe = smoothstep(-0.25, 0.35, field);

  vec3 indigo = vec3(0.059, 0.110, 0.243);
  vec3 cobalt = vec3(0.145, 0.310, 0.569);
  vec3 ochre = vec3(0.878, 0.647, 0.243);
  vec3 ivory = vec3(0.953, 0.922, 0.847);

  vec3 rgb = mix(indigo, cobalt, lobe);
  rgb = mix(rgb, ochre, front * 0.82);
  rgb = mix(rgb, ivory, pow(front, 2.4) * 0.9);
  float vig = 1.0 - 0.28 * dot(uv - 0.5, uv - 0.5);
  gl_FragColor = vec4(clamp(rgb * vig, 0.0, 1.0), 1.0);
}"""
    },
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

    let start = performance.now();
    let audioBass = 0, audioMid = 0, audioHigh = 0;

    window.addEventListener("message", (e) => {{
      if (e.data && typeof e.data.bass === "number") audioBass = e.data.bass;
      if (e.data && typeof e.data.mid === "number") audioMid = e.data.mid;
      if (e.data && typeof e.data.high === "number") audioHigh = e.data.high;
    }});

    function resize() {{
      const dpr = Math.min(window.devicePixelRatio || 1, 2);
      canvas.width = Math.floor(window.innerWidth * dpr);
      canvas.height = Math.floor(window.innerHeight * dpr);
      gl.viewport(0, 0, canvas.width, canvas.height);
    }}
    window.addEventListener("resize", resize);
    resize();

    function render(now) {{
      const t = (now - start) * 0.001;
      gl.uniform2f(resLoc, canvas.width, canvas.height);
      gl.uniform1f(tLoc, t);
      gl.uniform1f(aspectLoc, canvas.width / Math.max(1, canvas.height));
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
  c bg 0.085 0.105 0.135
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
  id synth
  pos 360 1024
  s code {escaped}
end
node 3 Utility Audio Out
  id speakers
  pos 760 1024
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
note synth 0 notes
aud speakers 0 synth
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

    print("\n=== PACK 65 GATE REPORT ===")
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
