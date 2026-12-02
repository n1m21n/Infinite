#!/usr/bin/env python3
"""Build and Gate Runner for Creative Expansion Pack 64.
Generates 10 items across the 5 core creative families:
1. Sketch 2D (cyanotype-botanical-herbarium, risograph-halftone-overprint)
2. Sketch 3D (snelson-tensegrity-mast-3d, catenary-ribbed-vault-3d)
3. Field Synth (trautonium-subharmonic-synth, glass-harmonica-crystal-synth)
4. Field Effects (leslie-rotary-cabinet-fx, polyrhythmic-dub-matrix-fx)
5. Field Pixel & Embeds (suminagashi-ink-marbling, bessel-drumhead-interference)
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

TMP_DIR = "/tmp/pack64_build"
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
        "slug": "cyanotype-botanical-herbarium",
        "title": "Cyanotype Botanical Herbarium",
        "description": "Prussian-blue cyanotype photogram plate with dichotomous botanical fronds, sensitized wash bands, and archival specimen registration.",
        "tags": ["cyanotype", "photogram", "botanical", "prussian", "herbarium", "procedural", "sketch"],
        "code": """// Cyanotype Botanical Herbarium - Infinite Library (Sketch 2D)
param("depth", 5, 3, 6);
param("spread", 0.46, 0.25, 0.75);
param("sway", 0.35, 0.0, 1.0);
param("exposure", 0.85, 0.5, 1.2);

function draw(t) {
  // Deep Prussian-blue sensitized ground (#092652)
  background(0.035, 0.149, 0.322);
  const w = width;
  const h = height;
  const ph = t * 0.35;
  const maxD = floor(depth);

  // Subtle horizontal chemical brush-wash striations
  noStroke();
  for (let i = 0; i < 24; i++) {
    const y = (i / 24) * h;
    const tone = 0.03 + 0.025 * sin(i * 1.7 + 0.4);
    fill(0.03 + tone * 0.4, 0.14 + tone, 0.31 + tone * 1.4, 0.45);
    rect(0, y, w, h / 24 + 2);
  }

  // Soft solar halo behind primary specimen
  for (let r = 6; r >= 1; r--) {
    const rad = w * (0.14 + r * 0.075);
    fill(0.08, 0.26, 0.52, 0.085 * exposure);
    circle(w * 0.5, h * 0.54, rad);
  }

  // Recursive dichotomous algae frond helper
  function drawFrond(x, y, ang, len, thick, lvl, side) {
    if (lvl <= 0 || len < 4) return;
    const bend = sin(ph + lvl * 0.9 + side) * 0.06 * sway;
    const a1 = ang + bend;
    const mx = x + cos(a1) * len * 0.52 - sin(a1) * len * 0.08 * side;
    const my = y + sin(a1) * len * 0.52 + cos(a1) * len * 0.08 * side;
    const nx = x + cos(a1) * len;
    const ny = y + sin(a1) * len;

    // Translucent outer cyan-halo bleed
    stroke(0.45, 0.68, 0.90, 0.28 * exposure);
    strokeWeight(thick * 2.2);
    line(x, y, mx, my);
    line(mx, my, nx, ny);

    // Crisp sun-bleached paper-white core (#E6F1FB)
    const bright = 0.62 + 0.34 * (lvl / maxD);
    stroke(0.86 * bright, 0.93 * bright, 0.99 * bright, 0.88 * exposure);
    strokeWeight(thick);
    line(x, y, mx, my);
    line(mx, my, nx, ny);

    const sp = spread * (0.85 + 0.15 * sin(lvl * 1.3));
    drawFrond(nx, ny, a1 - sp, len * 0.71, thick * 0.72, lvl - 1, -1);
    drawFrond(nx, ny, a1 + sp * 0.92, len * 0.68, thick * 0.70, lvl - 1, 1);
  }

  // Primary central Dictyota specimen cluster
  const baseX = w * 0.5;
  const baseY = h * 0.78;
  const fan = [-0.95, -0.52, -0.14, 0.22, 0.60, 0.98];
  for (let i = 0; i < fan.length; i++) {
    const a = -PI * 0.5 + fan[i] * 0.78;
    const l = h * (0.145 + (i % 2) * 0.028);
    drawFrond(baseX + fan[i] * 18, baseY, a, l, 7.5, maxD, (i % 2 === 0) ? 1 : -1);
  }

  // Secondary upper-left & upper-right floating spores / smaller fronds
  drawFrond(w * 0.22, h * 0.30, -PI * 0.45, h * 0.068, 4.2, max(2, maxD - 1), 1);
  drawFrond(w * 0.78, h * 0.28, -PI * 0.55, h * 0.065, 4.0, max(2, maxD - 1), -1);

  // Fine root rhizoids & micro-bubbles
  noStroke();
  for (let i = 0; i < 42; i++) {
    const ang = i * 2.39996;
    const rad = w * (0.04 + 0.38 * ((i * 37 % 100) / 100));
    const px = w * 0.5 + cos(ang) * rad;
    const py = h * 0.50 + sin(ang) * rad * 0.85;
    fill(0.84, 0.92, 0.99, 0.35 + 0.25 * sin(i + ph));
    circle(px, py, 1.5 + (i % 3) * 1.1);
  }

  // Archival plate double border & specimen label plaque
  const m = w * 0.055;
  noFill();
  stroke(0.84, 0.92, 0.99, 0.68);
  strokeWeight(2.0);
  rect(m, m, w - m * 2, h - m * 2);
  stroke(0.60, 0.78, 0.95, 0.38);
  strokeWeight(1.0);
  rect(m + 8, m + 8, w - (m + 8) * 2, h - (m + 8) * 2);

  // Specimen caption plate at bottom center
  noStroke();
  fill(0.05, 0.19, 0.39, 0.88);
  rect(w * 0.31, h * 0.845, w * 0.38, h * 0.065);
  stroke(0.85, 0.93, 0.99, 0.65);
  strokeWeight(1.2);
  noFill();
  rect(w * 0.31, h * 0.845, w * 0.38, h * 0.065);
  noStroke();
  fill(0.88, 0.94, 1.0, 0.85);
  rect(w * 0.35, h * 0.866, w * 0.30, 3.0);
  fill(0.70, 0.84, 0.96, 0.75);
  rect(w * 0.39, h * 0.884, w * 0.22, 2.2);
}"""
    },
    {
        "slug": "risograph-halftone-overprint",
        "title": "Risograph Halftone Overprint",
        "description": "Two-drum fluorescent vermilion and cobalt risograph halftone screen with intentional drum misregistration and editorial crop marks.",
        "tags": ["risograph", "halftone", "overprint", "zine", "print", "procedural", "sketch"],
        "code": """// Risograph Halftone Overprint - Infinite Library (Sketch 2D)
param("gridN", 22, 14, 32);
param("misreg", 0.38, 0.0, 1.0);
param("contrast", 0.78, 0.4, 1.0);
param("phase", 0.25, 0.0, 1.0);

function draw(t) {
  // Warm off-white zine paper stock (#F3EDE2)
  background(0.953, 0.929, 0.886);
  const w = width;
  const h = height;
  const margin = min(w, h) * 0.075;
  const innerW = w - margin * 2;
  const innerH = h - margin * 2;
  const n = floor(gridN);
  const step = innerW / n;
  const ph = t * 0.30 + phase * TAU;
  const shift = misreg * step * 0.42;

  noStroke();

  // Pass 1: Fluorescent Vermilion-Orange Drum (#EB4E27) halftone field
  for (let r = 0; r < n; r++) {
    for (let c = 0; c < n; c++) {
      const u = (c + 0.5) / n - 0.5;
      const v = (r + 0.5) / n - 0.5;
      const dist = sqrt(u * u + v * v);
      const wave = 0.5 + 0.5 * sin(dist * 14.0 - ph + atan2(v, u) * 2.0);
      const rad = step * (0.12 + 0.40 * wave * contrast);
      const cx = margin + (c + 0.5) * step - shift;
      const cy = margin + (r + 0.5) * step - shift * 0.6;
      fill(0.922, 0.306, 0.153, 0.84);
      circle(cx, cy, rad);
    }
  }

  // Pass 2: Deep Cobalt Ink Drum (#1A3B8E) rotated interference screen
  for (let r = 0; r < n; r++) {
    for (let c = 0; c < n; c++) {
      const u = (c + 0.5) / n - 0.5;
      const v = (r + 0.5) / n - 0.5;
      const band = 0.5 + 0.5 * cos((u * 0.86 - v * 0.50) * 16.0 + ph * 0.8);
      if (band < 0.22) continue;
      const rad = step * (0.10 + 0.36 * band * contrast);
      const cx = margin + (c + 0.5) * step + shift * 0.9;
      const cy = margin + (r + 0.5) * step + shift * 0.7;
      fill(0.102, 0.231, 0.557, 0.76);
      circle(cx, cy, rad);
    }
  }

  // Pass 3: Bold Charcoal Ink (#1A1918) geometric zine stencil bars
  fill(0.102, 0.098, 0.094, 0.92);
  rect(margin, margin + innerH * 0.46, innerW * 0.62, innerH * 0.055);
  rect(margin + innerW * 0.66, margin + innerH * 0.14, innerW * 0.045, innerH * 0.72);

  // Registration crop marks & color calibration swatches
  stroke(0.102, 0.098, 0.094, 0.85);
  strokeWeight(1.8);
  const cm = 14;
  const corners = [
    [margin, margin],
    [w - margin, margin],
    [margin, h - margin],
    [w - margin, h - margin]
  ];
  for (let i = 0; i < 4; i++) {
    const x = corners[i][0];
    const y = corners[i][1];
    line(x - cm, y, x + cm, y);
    line(x, y - cm, x, y + cm);
  }

  noStroke();
  fill(0.922, 0.306, 0.153);
  rect(margin, h - margin * 0.55, 22, 10);
  fill(0.102, 0.231, 0.557);
  rect(margin + 28, h - margin * 0.55, 22, 10);
  fill(0.102, 0.098, 0.094);
  rect(margin + 56, h - margin * 0.55, 22, 10);
}"""
    },
]

# -------------------------------------------------------------
# 2. Sketch 3D Sources
# -------------------------------------------------------------
SKETCH_3D_ITEMS = [
    {
        "slug": "snelson-tensegrity-mast-3d",
        "title": "Snelson Tensegrity Mast 3D",
        "description": "Six-tier helical tensegrity mast of canted brushed-aluminum compression struts suspended by fine steel tension cables.",
        "tags": ["tensegrity", "snelson", "sculpture", "architecture", "equilibrium", "3d", "sketch"],
        "code": """// Snelson Tensegrity Mast 3D - Infinite Library (Sketch 3D)
param("tiers", 6, 3, 8);
param("twist", 0.58, 0.3, 1.0);
param("orbit", 0.20, 0.0, 0.6);

function draw(t) {
  scale(0.68);
  rotateY(0.45 + t * orbit);
  rotateX(0.24);

  const nTiers = floor(tiers);
  const tierH = 0.54;
  const baseY = -nTiers * tierH * 0.45;

  // Architectural slate plinth
  push();
  translate(0, baseY - 0.18, 0);
  fill(0.18, 0.20, 0.23);
  cylinder(1.55, 0.16);
  translate(0, 0.09, 0);
  fill(0.55, 0.58, 0.63);
  cylinder(1.42, 0.03);
  pop();

  for (let k = 0; k < nTiers; k++) {
    const r = 0.88 * pow(0.89, k);
    const y0 = baseY + k * tierH;
    const rot0 = k * 0.52 * twist;
    const strutLen = tierH * 1.48;

    for (let i = 0; i < 3; i++) {
      const a = rot0 + i * (TAU / 3);
      const px = cos(a) * r * 0.55;
      const pz = sin(a) * r * 0.55;

      // Brushed aluminum compression strut
      push();
      translate(px, y0 + tierH * 0.55, pz);
      rotateY(-a);
      rotateZ(0.54 * twist);
      rotateX(0.26);
      fill(0.84, 0.87, 0.91);
      cylinder(0.042 * pow(0.94, k), strutLen);

      // Machined dark steel end-caps
      fill(0.28, 0.31, 0.36);
      push();
      translate(0, strutLen * 0.5, 0);
      sphere(0.052 * pow(0.94, k));
      pop();
      push();
      translate(0, -strutLen * 0.5, 0);
      sphere(0.052 * pow(0.94, k));
      pop();
      pop();

      // Fine vertical-diagonal steel tension cable
      const cAng = a + 0.35;
      push();
      translate(cos(cAng) * r * 0.65, y0 + tierH * 0.5, sin(cAng) * r * 0.65);
      rotateY(-cAng);
      rotateZ(-0.18);
      fill(0.45, 0.50, 0.56);
      cylinder(0.009, tierH * 1.12);
      pop();
    }

    // Horizontal tension ring at tier crown
    push();
    translate(0, y0 + tierH * 0.95, 0);
    rotateX(PI * 0.5);
    fill(0.52, 0.57, 0.64);
    torus(r * 0.62, 0.009);
    pop();
  }
}"""
    },
    {
        "slug": "catenary-ribbed-vault-3d",
        "title": "Catenary Ribbed Vault 3D",
        "description": "Inverted hanging-chain catenary masonry vault with eight radial parabolic ribs, concentric tension rings, and an oculus keystone.",
        "tags": ["catenary", "gaudi", "vault", "architecture", "masonry", "3d", "sketch"],
        "code": """// Catenary Ribbed Vault 3D - Infinite Library (Sketch 3D)
param("ribs", 8, 6, 12);
param("archHeight", 1.85, 1.1, 2.4);
param("orbit", 0.16, 0.0, 0.6);

function draw(t) {
  scale(0.65);
  rotateY(0.38 + sin(t * orbit) * 0.45);
  rotateX(0.32);

  const nRibs = floor(ribs);
  const span = 1.65;
  const segs = 12;

  // Travertine stone floor plinth
  push();
  translate(0, -0.92, 0);
  fill(0.24, 0.21, 0.19);
  cylinder(2.15, 0.16);
  translate(0, 0.09, 0);
  fill(0.72, 0.65, 0.56);
  cylinder(1.98, 0.04);
  pop();

  // Radial catenary ribs
  for (let r = 0; r < nRibs; r++) {
    const az = r * (TAU / nRibs);
    for (let s = 0; s < segs; s++) {
      const u0 = s / segs;
      const u1 = (s + 1) / segs;
      const um = 0.5 * (u0 + u1);
      const y0 = -0.82 + archHeight * (1.0 - pow(u0, 1.85));
      const y1 = -0.82 + archHeight * (1.0 - pow(u1, 1.85));
      const ym = 0.5 * (y0 + y1);
      const rad = 0.28 + um * (span - 0.28);
      const dx = (u1 - u0) * (span - 0.28);
      const dy = y1 - y0;
      const segLen = sqrt(dx * dx + dy * dy);
      const pitch = atan2(dy, dx);

      push();
      rotateY(az);
      translate(rad, ym, 0);
      rotateZ(pitch);
      const shade = 0.78 + 0.16 * (1.0 - um);
      fill(0.84 * shade, 0.76 * shade, 0.66 * shade);
      box(segLen * 1.06, 0.11, 0.14);
      pop();
    }

    // Base masonry buttress pier
    push();
    rotateY(az);
    translate(span, -0.76, 0);
    fill(0.58, 0.51, 0.44);
    box(0.26, 0.28, 0.26);
    pop();
  }

  // Concentric transverse bronze/stone tension rings
  const ringU = [0.28, 0.56, 0.82];
  for (let i = 0; i < ringU.length; i++) {
    const u = ringU[i];
    const ry = -0.82 + archHeight * (1.0 - pow(u, 1.85));
    const rr = 0.28 + u * (span - 0.28);
    push();
    translate(0, ry, 0);
    rotateX(PI * 0.5);
    fill(0.62, 0.49, 0.36);
    torus(rr, 0.036);
    pop();
  }

  // Crown oculus keystone ring
  push();
  translate(0, -0.82 + archHeight, 0);
  rotateX(PI * 0.5);
  fill(0.86, 0.78, 0.68);
  torus(0.28, 0.065);
  pop();
}"""
    },
]

# -------------------------------------------------------------
# 3. Field Synth Sources
# -------------------------------------------------------------
SYNTH_ITEMS = [
    {
        "slug": "trautonium-subharmonic-synth",
        "title": "Trautonium Subharmonic Synth",
        "description": "Four-voice subharmonic frequency-divider mixture (f/1, f/2, f/3, f/5) routed through dual formant bandpass resonators and tube warmth.",
        "tags": ["trautonium", "subharmonic", "formant", "analog", "vintage", "synth"],
        "params": {"subMix": 0.68, "formantHz": 820.0, "resonance": 0.62, "drive": 1.65},
        "code": """# Trautonium Subharmonic Synth (Field Synth)
param float subMix = 0.68 [0.0, 1.0];
param float formantHz = 820.0 [220.0, 2800.0];
param float resonance = 0.62 [0.1, 0.92];
param float drive = 1.65 [0.8, 3.5];

state float p1 = 0; state float p2 = 0; state float p3 = 0;
state float bp1 = 0; state float lp1 = 0; state float env = 0;

env = if(gate > 0.5, env + (1.0 - env) * 0.004, env * 0.9985);

f0 = clamp(freq, 45.0, 2200.0);
p1 = (p1 + f0 / sr) % 1.0;
p2 = (p2 + (f0 * 0.5) / sr) % 1.0;
p3 = (p3 + (f0 * 0.333333) / sr) % 1.0;

raw = (p1 * 2.0 - 1.0) * 0.48 + ((p2 * 2.0 - 1.0) * 0.36 + (p3 * 2.0 - 1.0) * 0.26) * subMix;

g1 = clamp(6.2831853 * formantHz / sr, 0.02, 0.85);
q = clamp(1.0 - resonance * 0.80, 0.12, 0.92);
bp1 = bp1 + g1 * (raw - lp1 - q * bp1);
lp1 = lp1 + g1 * bp1;

tone = (raw * 0.28 + bp1 * 0.62 + lp1 * 0.24) * env * drive;
out = (tone / (1.0 + abs(tone))) * 0.65;
"""
    },
    {
        "slug": "glass-harmonica-crystal-synth",
        "title": "Glass Harmonica Crystal Synth",
        "description": "Bowed crystal goblet modal oscillator with inharmonic partials (1.0, 2.756, 5.404), slow friction attack, and rotational beating.",
        "tags": ["glass-harmonica", "crystal", "modal", "bowed", "ambient", "synth"],
        "params": {"shimmer": 0.48, "spinHz": 2.4, "bloom": 0.55, "warmth": 1.35},
        "code": """# Glass Harmonica Crystal Synth (Field Synth)
param float shimmer = 0.48 [0.0, 1.0];
param float spinHz = 2.4 [0.3, 8.0];
param float bloom = 0.55 [0.1, 1.0];
param float warmth = 1.35 [0.8, 2.5];

state float p1 = 0; state float p1b = 0; state float p2 = 0; state float p3 = 0;
state float lfo = 0; state float env = 0;

f0 = clamp(freq, 65.0, 2400.0);
p1 = (p1 + f0 / sr) % 1.0;
p1b = (p1b + (f0 * 1.0018) / sr) % 1.0;
p2 = (p2 + min(f0 * 2.756, sr * 0.42) / sr) % 1.0;
p3 = (p3 + min(f0 * 5.404, sr * 0.42) / sr) % 1.0;
lfo = (lfo + spinHz / sr) % 1.0;

spin = 0.82 + 0.18 * sin(6.2831853 * lfo);
atk = 0.00035 + (1.0 - bloom) * 0.0018;
env = if(gate > 0.5, env + (1.0 - env) * atk, env * 0.9992);

m1 = sin(6.2831853 * p1) * 0.58 + sin(6.2831853 * p1b) * 0.32;
m2 = sin(6.2831853 * p2) * (0.24 * shimmer);
m3 = sin(6.2831853 * p3) * (0.10 * shimmer);

sig = (m1 + m2 + m3) * spin * env * warmth;
out = (sig / (1.0 + abs(sig))) * 0.78;
"""
    },
]

# -------------------------------------------------------------
# 4. Field Effects Sources
# -------------------------------------------------------------
FX_ITEMS = [
    {
        "slug": "leslie-rotary-cabinet-fx",
        "title": "Leslie Rotary Cabinet FX",
        "description": "Dual-band rotary horn and bass drum speaker cabinet with crossover splitting, quadrature Doppler phase dispersion, and tube saturation.",
        "tags": ["leslie", "rotary", "speaker", "doppler", "chorus", "effect"],
        "params": {"hornHz": 5.2, "drumHz": 1.1, "depth": 0.65, "drive": 1.45},
        "code": """# Leslie Rotary Cabinet FX (Field Effect)
param float hornHz = 5.2 [0.5, 9.5];
param float drumHz = 1.1 [0.3, 6.0];
param float depth = 0.65 [0.0, 1.0];
param float drive = 1.45 [0.8, 3.0];

state float lp = 0; state float phHorn = 0; state float phDrum = 0;
state float ap1 = 0; state float ap2 = 0; state float ap3 = 0;

x = (in * drive) / (1.0 + abs(in * drive * 0.65));
g = clamp(2.0 * 3.1415926 * 800.0 / sr, 0.01, 0.5);
lp = lp + g * (x - lp);
lo = lp;
hi = x - lp;

phHorn = (phHorn + hornHz / sr) % 1.0;
phDrum = (phDrum + drumHz / sr) % 1.0;

sHorn = sin(6.2831853 * phHorn);
cHorn = cos(6.2831853 * phHorn);
sDrum = sin(6.2831853 * phDrum);

# Three-stage modulated allpass dispersion for rotary Doppler sweep
k = clamp(0.45 + 0.38 * depth * sHorn, -0.88, 0.88);
y1 = -k * hi + ap1; ap1 = hi + k * y1;
y2 = -k * y1 + ap2; ap2 = y1 + k * y2;
y3 = -k * y2 + ap3; ap3 = y2 + k * y3;

hornAm = 1.0 + 0.34 * depth * cHorn;
drumAm = 1.0 + 0.24 * depth * sDrum;
out = clamp((lo * drumAm + y3 * hornAm) * 0.36, -0.90, 0.90);
"""
    },
    {
        "slug": "polyrhythmic-dub-matrix-fx",
        "title": "Polyrhythmic Dub Matrix FX",
        "description": "Cross-coupled dotted-eighth and triplet allpass dub matrix with resonant feedback filtering and warm tape saturation.",
        "tags": ["dub", "delay", "polyrhythmic", "tape", "filter", "effect"],
        "params": {"dispersion": 0.62, "feedback": 0.58, "toneHz": 2400.0, "mix": 0.55},
        "code": """# Polyrhythmic Dub Matrix FX (Field Effect)
param float dispersion = 0.62 [0.1, 0.92];
param float feedback = 0.58 [0.0, 0.86];
param float toneHz = 2400.0 [400.0, 7500.0];
param float mix = 0.55 [0.0, 1.0];

state float a1 = 0; state float a2 = 0; state float a3 = 0; state float a4 = 0;
state float fbLp = 0; state float fbHp = 0; state float fb = 0; state float wowP = 0;

wowP = (wowP + 0.42 / sr) % 1.0;
wow = 0.05 * sin(6.2831853 * wowP);

g1 = clamp(0.32 + 0.54 * dispersion + wow, -0.88, 0.88);
g2 = clamp(0.48 + 0.42 * dispersion - wow, -0.88, 0.88);
g3 = clamp(0.61 + 0.28 * dispersion + wow * 0.6, -0.88, 0.88);
g4 = clamp(0.74 + 0.16 * dispersion - wow * 0.5, -0.88, 0.88);

src = in + fb * feedback;
y1 = -g1 * src + a1; a1 = src + g1 * y1;
y2 = -g2 * y1 + a2; a2 = y1 + g2 * y2;
y3 = -g3 * y2 + a3; a3 = y2 + g3 * y3;
y4 = -g4 * y3 + a4; a4 = y3 + g4 * y4;

gLp = clamp(2.0 * 3.1415926 * toneHz / sr, 0.02, 0.85);
fbLp = fbLp + gLp * (y4 - fbLp);
fbHp = fbHp + 0.008 * (fbLp - fbHp);
clean = fbLp - fbHp;
fb = clean / (1.0 + abs(clean * 0.75));
out = (in * (1.0 - mix * 0.5) + fb * mix) * 0.76;
"""
    },
]

# -------------------------------------------------------------
# 5. Field Pixel & WebGL Embed Sources
# -------------------------------------------------------------
PIXEL_ITEMS = [
    {
        "slug": "suminagashi-ink-marbling",
        "title": "Suminagashi Ink Marbling",
        "description": "Floating sumi and indigo ink rings sheared by curl-advected fluid vortices across warm kozo washi paper.",
        "embed_desc": "Audio-reactive suminagashi floating-ink marbling shader on kozo washi paper.",
        "tags": ["suminagashi", "marbling", "ink", "washi", "fluid", "pixel", "shader"],
        "params": {"rings": 16.0, "shear": 1.35, "drift": 0.28},
        "code": """# Suminagashi Ink Marbling (Field Pixel)
param float rings = 16.0 [6.0, 32.0];
param float shear = 1.35 [0.2, 3.0];
param float drift = 0.28 [0.0, 1.0];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
r = length(p);

# Multi-octave fluid vortex advection
v1x = sin(p.y * 4.2 + t * drift * 0.9) + 0.5 * cos(p.x * 6.8 - t * drift * 0.6);
v1y = cos(p.x * 4.4 - t * drift * 0.8) + 0.5 * sin(p.y * 6.5 + t * drift * 0.5);
q = p + vec2(v1x, v1y) * 0.14 * shear;

v2x = sin(q.y * 8.6 - q.x * 3.4 + t * drift * 0.4);
v2y = cos(q.x * 8.2 + q.y * 3.7 - t * drift * 0.35);
w = q + vec2(v2x, v2y) * 0.075 * shear;

d = length(w) + 0.07 * sin(p.x * 6.0 - p.y * 5.0 + r * 4.5);
band = fract(d * rings * 0.65);
ink = smoothstep(0.18, 0.24, band) * (1.0 - smoothstep(0.58, 0.66, band));
indigo = smoothstep(0.66, 0.72, band) * (1.0 - smoothstep(0.84, 0.90, band));

paper = vec3(0.847, 0.804, 0.722) - 0.03 * sin(uv.x * 90.0) * cos(uv.y * 70.0);
sumi = vec3(0.141, 0.157, 0.173);
slate = vec3(0.231, 0.322, 0.400);

rgb = mix(paper, sumi, ink * 0.92);
rgb = mix(rgb, slate, indigo * 0.82);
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
  vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
  float ang = atan(p.y, p.x);
  float r = length(p);

  float shear = 1.35 + audio_bass * 0.65;
  float drift = 0.28 + audio_mid * 0.25;

  float v1x = sin(p.y * 4.2 + t * drift * 0.9) + 0.5 * cos(p.x * 6.8 - t * drift * 0.6);
  float v1y = cos(p.x * 4.4 - t * drift * 0.8) + 0.5 * sin(p.y * 6.5 + t * drift * 0.5);
  vec2 q = p + vec2(v1x, v1y) * 0.14 * shear;

  float v2x = sin(q.y * 8.6 - q.x * 3.4 + t * drift * 0.4);
  float v2y = cos(q.x * 8.2 + q.y * 3.7 - t * drift * 0.35);
  vec2 w = q + vec2(v2x, v2y) * 0.075 * shear;

  float d = length(w) + 0.08 * sin(ang * 3.0 + r * 5.0);
  float rings = 16.0 + audio_high * 4.0;
  float band = fract(d * rings * 0.65);
  float ink = smoothstep(0.18, 0.24, band) * (1.0 - smoothstep(0.58, 0.66, band));
  float indigo = smoothstep(0.66, 0.72, band) * (1.0 - smoothstep(0.84, 0.90, band));

  vec3 paper = vec3(0.847, 0.804, 0.722) - 0.03 * sin(uv.x * 90.0) * cos(uv.y * 70.0);
  vec3 sumi = vec3(0.141, 0.157, 0.173);
  vec3 slate = vec3(0.231, 0.322, 0.400);

  vec3 rgb = mix(paper, sumi, ink * 0.92);
  rgb = mix(rgb, slate, indigo * 0.82);
  float vig = 1.0 - 0.28 * dot(uv - 0.5, uv - 0.5);
  gl_FragColor = vec4(clamp(rgb * vig, 0.0, 1.0), 1.0);
}"""
    },
    {
        "slug": "bessel-drumhead-interference",
        "title": "Bessel Drumhead Interference",
        "description": "Circular membrane Bessel eigenmodes producing incandescent amber and gold standing-wave nodal contours on deep obsidian.",
        "embed_desc": "Audio-reactive Bessel drumhead nodal eigenmode interference shader.",
        "tags": ["bessel", "eigenmode", "interference", "acoustics", "standing-wave", "pixel", "shader"],
        "params": {"radialK": 18.0, "angularM": 5.0, "sharpness": 6.5},
        "code": """# Bessel Drumhead Interference (Field Pixel)
param float radialK = 18.0 [8.0, 36.0];
param float angularM = 5.0 [2.0, 12.0];
param float sharpness = 6.5 [2.0, 14.0];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
r = length(p) * 2.15;
u = p / max(length(p), 0.0001);
c1 = u.x; s1 = u.y;
c2 = c1 * c1 - s1 * s1; s2 = 2.0 * c1 * s1;
c4 = c2 * c2 - s2 * s2; s4 = 2.0 * c2 * s2;
c5 = c4 * c1 - s4 * s1; s5 = s4 * c1 + c4 * s1;
c7 = c5 * c2 - s5 * s2; s7 = s5 * c2 + c5 * s2;

m1 = floor(angularM);
m2 = m1 + 2.0;
j1 = cos(r * radialK - m1 * 1.5708 - 0.7854) / sqrt(max(r * 2.4, 0.18));
j2 = cos(r * (radialK * 0.72) - m2 * 1.5708 - 0.7854) / sqrt(max(r * 2.4, 0.18));

angA = c5 * cos(t * 0.45) - s5 * sin(t * 0.45);
angB = c7 * cos(t * 0.32) + s7 * sin(t * 0.32);
amp = j1 * angA + 0.65 * j2 * angB;
nodal = exp(-abs(amp) * sharpness);
crest = clamp(abs(amp) * 0.45, 0.0, 1.0);
mask = 1.0 - smoothstep(0.86, 0.94, r * 0.95);

bg = vec3(0.039, 0.051, 0.078);
navy = vec3(0.141, 0.188, 0.267);
amber = vec3(0.902, 0.541, 0.180);
gold = vec3(0.965, 0.847, 0.612);

rgb = mix(bg, navy, crest * 0.85);
rgb = mix(rgb, amber, nodal * 0.78);
rgb = mix(rgb, gold, pow(nodal, 2.2) * 0.95);
col = clamp(mix(bg * 0.8, rgb, mask), 0.0, 1.0);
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
  float r = length(p) * 2.15;
  float theta = atan(p.y, p.x);

  float radialK = 18.0 + audio_bass * 8.0;
  float m1 = 5.0;
  float m2 = 7.0;
  float j1 = cos(r * radialK - m1 * 1.5708 - 0.7854) / sqrt(max(r * 2.4, 0.18));
  float j2 = cos(r * (radialK * 0.72) - m2 * 1.5708 - 0.7854) / sqrt(max(r * 2.4, 0.18));

  float amp = j1 * cos(m1 * theta + t * (0.45 + audio_mid * 0.4)) + 0.65 * j2 * cos(m2 * theta - t * 0.32);
  float sharpness = 6.5 + audio_high * 3.5;
  float nodal = exp(-abs(amp) * sharpness);
  float crest = clamp(abs(amp) * 0.45, 0.0, 1.0);
  float mask = 1.0 - smoothstep(0.86, 0.94, r * 0.95);

  vec3 bg = vec3(0.039, 0.051, 0.078);
  vec3 navy = vec3(0.141, 0.188, 0.267);
  vec3 amber = vec3(0.902, 0.541, 0.180);
  vec3 gold = vec3(0.965, 0.847, 0.612);

  vec3 rgb = mix(bg, navy, crest * 0.85);
  rgb = mix(rgb, amber, nodal * 0.78);
  rgb = mix(rgb, gold, pow(nodal, 2.2) * 0.95);
  gl_FragColor = vec4(clamp(mix(bg * 0.8, rgb, mask), 0.0, 1.0), 1.0);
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
  i note1 52
  i note2 55
  i note3 59
  i note4 60
  i note5 59
  i note6 55
  i note7 52
  i note8 48
  i note9 55
  i note10 59
  i note11 64
  i note12 59
  i note13 55
  i note14 52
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
  pos 720 1024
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

    print("\n=== PACK 64 GATE REPORT ===")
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
