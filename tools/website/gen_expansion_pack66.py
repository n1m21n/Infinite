#!/usr/bin/env python3
"""Build and Gate Runner for Creative Expansion Pack 66.
Generates 10 items across the 5 core creative families:
1. Sketch 2D (lissitzky-proun-axonometry, kirigami-radial-pleats)
2. Sketch 3D (bauhaus-cantilever-stage-3d, dieste-gaussian-vault-3d)
3. Field Synth (pipe-organ-flue-synth, waveguide-bell-carillon-synth)
4. Field Effects (magnetic-tape-azimuth-fx, shepard-barberpole-phaser-fx)
5. Field Pixel & Embeds (birefringent-calcite-lattice, heliostat-parabolic-caustics)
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

TMP_DIR = "/tmp/pack66_build"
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
        "slug": "lissitzky-proun-axonometry",
        "title": "Lissitzky Proun Axonometry",
        "description": "Constructivist Proun axonometric study balancing a cantilevered vermilion beam, cerulean slab, carbon flywheel, and archival drafting marks.",
        "tags": ["constructivist", "proun", "lissitzky", "axonometric", "bauhaus", "geometric", "sketch"],
        "code": """// Lissitzky Proun Axonometry - Infinite Library (Sketch 2D)
param("tilt", 0.34, 0.15, 0.55);
param("tension", 0.72, 0.3, 1.0);
param("drift", 0.35, 0.0, 1.0);
param("grain", 0.55, 0.0, 1.0);

function draw(t) {
  // Archival rag paper ground (#F2ECE0)
  background(0.949, 0.925, 0.878);
  const w = width;
  const h = height;
  const cx = w * 0.5;
  const cy = h * 0.5;

  // Outer archival mat border & hairline drafting frame
  const pad = w * 0.075;
  noFill();
  stroke(0.110, 0.114, 0.122, 0.78);
  strokeWeight(2.0);
  rect(pad, pad, w - pad * 2, h - pad * 2);

  stroke(0.55, 0.48, 0.38, 0.35);
  strokeWeight(1.0);
  rect(pad + 12, pad + 12, w - (pad + 12) * 2, h - (pad + 12) * 2);

  // Subtle orthogonal drafting grid
  stroke(0.110, 0.114, 0.122, 0.08);
  strokeWeight(1.0);
  for (let i = 1; i < 8; i++) {
    const gx = pad + (w - pad * 2) * (i / 8);
    const gy = pad + (h - pad * 2) * (i / 8);
    line(gx, pad, gx, h - pad);
    line(pad, gy, w - pad, gy);
  }

  const sway = sin(t * 0.75) * 0.03 * drift;
  const ang = -tilt + sway;

  // Cerulean axonometric slab (#4D8BC6)
  push();
  translate(cx - w * 0.02, cy - h * 0.06);
  rotate(ang * 0.45);
  noStroke();
  fill(0.302, 0.545, 0.776, 0.94);
  rect(-w * 0.14, -h * 0.16, w * 0.28, h * 0.28);
  // Shadowed side bevel
  fill(0.16, 0.32, 0.50, 0.9);
  quad(-w * 0.14, h * 0.12, w * 0.14, h * 0.12, w * 0.17, h * 0.155, -w * 0.11, h * 0.155);
  pop();

  // Carbon black flywheel disc (#1C1D1F)
  const discX = cx - w * 0.13;
  const discY = cy + h * 0.11;
  const discR = w * 0.125;
  noStroke();
  fill(0.110, 0.114, 0.122);
  circle(discX, discY, discR * 2.0);
  // Inner drafting crosshairs on disc
  stroke(0.949, 0.925, 0.878, 0.42);
  strokeWeight(1.2);
  line(discX - discR * 0.55, discY, discX + discR * 0.55, discY);
  line(discX, discY - discR * 0.55, discX, discY + discR * 0.55);

  // Cantilevered vermilion beam (#E1251B)
  push();
  translate(cx - w * 0.04, cy + h * 0.01);
  rotate(ang);
  noStroke();
  fill(0.882, 0.145, 0.106);
  rect(-w * 0.34, -h * 0.032, w * 0.56 * tension + w * 0.10, h * 0.064);
  // Vermilion wedge accent at lower right
  fill(0.882, 0.145, 0.106, 0.92);
  triangle(w * 0.16, h * 0.15, w * 0.34, h * 0.08, w * 0.22, h * 0.24);
  pop();

  // Ochre counterweight bar (#D9AF3D) & warm timber strut
  push();
  translate(discX + w * 0.02, discY + h * 0.01);
  rotate(ang * 0.2 - 0.12);
  noStroke();
  fill(0.851, 0.686, 0.239);
  rect(-w * 0.08, -h * 0.022, w * 0.14, h * 0.044);
  fill(0.76, 0.75, 0.72);
  rect(-w * 0.04, h * 0.022, w * 0.15, h * 0.024);
  pop();

  // Crisp long carbon tension needle & secondary cross-beam
  push();
  translate(cx + w * 0.05, cy - h * 0.04);
  rotate(ang * 0.85);
  noStroke();
  fill(0.110, 0.114, 0.122);
  rect(-w * 0.15, -h * 0.007, w * 0.52, h * 0.014);
  // Diagonal ochre timber cross-strut
  rotate(0.78);
  fill(0.82, 0.72, 0.50, 0.92);
  stroke(0.110, 0.114, 0.122, 0.75);
  strokeWeight(1.2);
  rect(w * 0.06, -h * 0.16, w * 0.026, h * 0.24);
  pop();

  // Fine archival registration ticks & stamped block
  stroke(0.110, 0.114, 0.122, 0.65);
  strokeWeight(1.4);
  for (let k = 0; k < 12; k++) {
    const tx = pad + 26 + k * 14;
    line(tx, h - pad - 24, tx, h - pad - (k % 4 === 0 ? 10 : 16));
  }
  noFill();
  stroke(0.882, 0.145, 0.106, 0.72);
  strokeWeight(1.5);
  rect(pad + 26, h - pad - 54, 96, 22);

  // Subtle paper grain specks
  if (grain > 0.05) {
    noStroke();
    const nDots = floor(140 * grain);
    for (let i = 0; i < nDots; i++) {
      const rx = ((i * 7919) % 997) / 997.0;
      const ry = ((i * 6271) % 991) / 991.0;
      fill(0.25, 0.22, 0.18, 0.08 * grain);
      circle(pad + rx * (w - pad * 2), pad + ry * (h - pad * 2), 2.2);
    }
  }
}""",
    },
    {
        "slug": "kirigami-radial-pleats",
        "title": "Kirigami Radial Pleats",
        "description": "Cut-and-folded radial kirigami paper relief with alternating sunlit ivory blades, slate shadow creases, and a deep terracotta core.",
        "tags": ["kirigami", "origami", "paper", "pleats", "radial", "relief", "sketch"],
        "code": """// Kirigami Radial Pleats - Infinite Library (Sketch 2D)
param("blades", 28, 16, 40);
param("twist", 0.42, 0.1, 0.85);
param("aperture", 0.24, 0.14, 0.36);
param("breathe", 0.35, 0.0, 1.0);

function draw(t) {
  // Warm Japanese washi ground (#EAE5DC)
  background(0.918, 0.898, 0.863);
  const w = width;
  const h = height;
  const cx = w * 0.5;
  const cy = h * 0.5;
  const n = floor(blades);

  // Outer terracotta paper ring (#C93B25)
  const outerR = w * 0.43;
  const midR = w * 0.345;
  const innerR = w * aperture * 0.55;

  // Soft cast drop shadow beneath the cut disc
  noStroke();
  fill(0.18, 0.16, 0.15, 0.14);
  circle(cx + 8, cy + 12, outerR * 2.02);

  fill(0.788, 0.231, 0.145);
  stroke(0.32, 0.11, 0.08, 0.55);
  strokeWeight(2.0);
  circle(cx, cy, outerR * 2.0);

  // Dark inner cavity behind lifted blades
  noStroke();
  fill(0.145, 0.141, 0.149);
  circle(cx, cy, midR * 2.0);

  // Alternating folded paper blades (lit ivory face + slate shadow face)
  const phase = sin(t * 0.85) * 0.12 * breathe;
  for (let i = 0; i < n; i++) {
    const a0 = (i / n) * (PI * 2.0) + phase;
    const a1 = ((i + 0.52) / n) * (PI * 2.0) + phase;
    const aTip = ((i + twist) / n) * (PI * 2.0) + phase;

    const x0 = cx + cos(a0) * midR;
    const y0 = cy + sin(a0) * midR;
    const x1 = cx + cos(a1) * midR;
    const y1 = cy + sin(a1) * midR;

    const xt = cx + cos(aTip) * innerR;
    const yt = cy + sin(aTip) * innerR;

    const aMid = (a0 + aTip) * 0.5 + 0.06;
    const xm = cx + cos(aMid) * (midR * 0.56);
    const ym = cy + sin(aMid) * (midR * 0.56);

    // Shadowed underside facet
    noStroke();
    const sh = 0.28 + 0.12 * sin(a0 * 2.0 + 0.8);
    fill(sh, sh * 0.98, sh * 0.96, 0.96);
    triangle(x0, y0, xm, ym, xt, yt);

    // Sunlit folded ivory face
    const lit = 0.86 + 0.10 * cos(a0 - 0.7);
    fill(lit, lit * 0.98, lit * 0.95);
    triangle(x1, y1, xm, ym, xt, yt);

    // Crisp fold ridge hairline
    stroke(0.16, 0.15, 0.16, 0.55);
    strokeWeight(1.1);
    line(xm, ym, xt, yt);
  }

  // Central terracotta medallion disc
  noStroke();
  fill(0.788, 0.231, 0.145);
  circle(cx, cy, innerR * 2.05);
  stroke(0.92, 0.90, 0.86, 0.45);
  strokeWeight(1.4);
  noFill();
  circle(cx, cy, innerR * 1.65);

  // Precision perimeter registration ticks
  stroke(0.15, 0.15, 0.17, 0.35);
  strokeWeight(1.2);
  for (let k = 0; k < 36; k++) {
    const ka = (k / 36) * (PI * 2.0);
    const rA = outerR + 14;
    const rB = outerR + (k % 3 === 0 ? 28 : 20);
    line(cx + cos(ka) * rA, cy + sin(ka) * rA, cx + cos(ka) * rB, cy + sin(ka) * rB);
  }
}""",
    },
]

# -------------------------------------------------------------
# 2. Sketch 3D Sources
# -------------------------------------------------------------
SKETCH_3D_ITEMS = [
    {
        "slug": "bauhaus-cantilever-stage-3d",
        "title": "Bauhaus Cantilever Stage 3D",
        "description": "Dessau Bauhaus architectural stage combining a stepped slate plinth, cantilevered concrete beams, brass tension struts, and primary counterweights.",
        "tags": ["bauhaus", "cantilever", "architecture", "brutalist", "3d", "procedural", "sketch-3d"],
        "code": """// Bauhaus Cantilever Stage 3D - Infinite Library (Sketch 3D)
param("floors", 4, 3, 6);
param("cantilever", 1.15, 0.6, 1.6);
param("sway", 0.25, 0.0, 0.8);

function draw(t) {
  const n = floor(floors);

  // Stepped dark slate base plinth
  push();
  translate(0, -0.82, 0);
  fill(0.14, 0.15, 0.19);
  box(3.1, 0.20, 2.7);
  pop();

  push();
  translate(0, -0.66, 0);
  fill(0.22, 0.24, 0.29);
  box(2.5, 0.12, 2.2);
  pop();

  // Vertical concrete core tower
  push();
  translate(-0.55, 0.28, -0.2);
  fill(0.84, 0.81, 0.76);
  box(0.56, 1.9, 0.72);
  pop();

  // Cantilevered concrete slabs with rhythmic offset
  for (let i = 0; i < n; i++) {
    const fy = -0.35 + i * 0.44;
    const reach = (1.1 + 0.35 * sin(i * 1.3)) * cantilever;
    const shift = 0.08 * sin(t * 0.9 + i * 0.8) * sway;
    push();
    translate(-0.2 + reach * 0.28 + shift, fy, (i % 2 === 0 ? 0.12 : -0.14));
    fill(0.87 - i * 0.04, 0.84 - i * 0.04, 0.78 - i * 0.03);
    box(reach, 0.10, 1.05);
    pop();
  }

  // Brushed brass vertical tension struts
  for (let s = 0; s < 3; s++) {
    push();
    translate(0.45 + s * 0.36, 0.15, -0.45 + s * 0.45);
    fill(0.78, 0.63, 0.29);
    cylinder(0.035, 1.85);
    pop();
  }

  // Primary geometric counterweights (cobalt cube, vermilion prism, ochre sphere)
  push();
  translate(0.72, -0.14 + 0.06 * sin(t * 1.1) * sway, 0.48);
  fill(0.24, 0.42, 0.61);
  box(0.42, 0.42, 0.42);
  pop();

  push();
  translate(-0.85, 0.55, 0.52);
  fill(0.72, 0.23, 0.18);
  box(0.26, 0.68, 0.26);
  pop();

  push();
  translate(0.88, 0.92 + 0.08 * cos(t * 0.8) * sway, -0.18);
  fill(0.82, 0.64, 0.24);
  sphere(0.22);
  pop();
}""",
    },
    {
        "slug": "dieste-gaussian-vault-3d",
        "title": "Dieste Gaussian Vault 3D",
        "description": "Reinforced-brick undulating Gaussian masonry vault inspired by Eladio Dieste, with rhythmic terracotta ribs and limestone piers.",
        "tags": ["dieste", "brick", "vault", "gaussian", "architecture", "3d", "sketch-3d"],
        "code": """// Dieste Gaussian Vault 3D - Infinite Library (Sketch 3D)
param("waves", 5, 3, 8);
param("arch", 1.05, 0.6, 1.5);
param("ripple", 0.22, 0.0, 0.8);

function draw(t) {
  const nRibs = 16;
  const nSeg = 11;
  const spanX = 2.8;
  const spanZ = 2.5;

  // Warm limestone floor slab
  push();
  translate(0, -0.78, 0);
  fill(0.91, 0.87, 0.80);
  box(3.3, 0.14, 3.0);
  pop();

  // Twin side colonnade piers
  for (let side = -1; side <= 1; side += 2) {
    for (let k = 0; k < 5; k++) {
      const pz = (k - 2) * 0.58;
      push();
      translate(side * 1.32, -0.22, pz);
      fill(0.24, 0.19, 0.17);
      box(0.18, 1.02, 0.18);
      pop();
    }
  }

  // Undulating Gaussian brick shell ribs
  for (let iz = 0; iz < nRibs; iz++) {
    const u = iz / (nRibs - 1);
    const pz = (u - 0.5) * spanZ;
    const waveH = 0.26 * sin(u * PI * waves + t * 0.9 * ripple);

    for (let ix = 0; ix < nSeg; ix++) {
      const v = (ix / (nSeg - 1)) * 2.0 - 1.0; // -1..1 across arch
      const px = v * (spanX * 0.5);
      const py = (0.85 - 0.92 * v * v) * arch + waveH * (1.0 - v * v * 0.6);
      const tilt = atan2(-1.84 * v * arch, spanX * 0.5);

      push();
      translate(px, py, pz);
      rotateZ(tilt);
      // Alternating terracotta brick & mortar-toned ribs
      const shade = 0.65 + 0.25 * (1.0 - abs(v));
      if (iz % 2 === 0) {
        fill(0.72 * shade, 0.32 * shade, 0.21 * shade);
      } else {
        fill(0.54 * shade, 0.24 * shade, 0.16 * shade);
      }
      box(0.29, 0.11, spanZ / nRibs * 0.92);
      pop();
    }
  }
}""",
    },
]

# -------------------------------------------------------------
# 3. Field Synth Sources
# -------------------------------------------------------------
SYNTH_ITEMS = [
    {
        "slug": "pipe-organ-flue-synth",
        "title": "Pipe Organ Flue Synth",
        "description": "Monumental additive flue-pipe organ combining six harmonic drawbar stops, initial windchest chiff noise, and gentle pipe detune beating.",
        "tags": ["organ", "pipe", "additive", "flue", "chiff", "synth", "field"],
        "params": {"principal": 0.82, "mixture": 0.54, "chiff": 0.35, "detune": 0.28, "warmth": 1.25},
        "code": """# Pipe Organ Flue Synth (Field Synth)
param float principal = 0.82 [0.1, 1.0];
param float mixture = 0.54 [0.0, 1.0];
param float chiff = 0.35 [0.0, 1.0];
param float detune = 0.28 [0.0, 1.0];
param float warmth = 1.25 [0.8, 2.0];

state float p1 = 0; state float p2 = 0;
state float env = 0; state float chiffEnv = 0; state float ns = 137; state float lp = 0;

f0 = clamp(freq, 40.0, 2200.0);
p1 = (p1 + f0 / sr) % 1.0;
p2 = (p2 + (f0 * (2.0 + 0.0022 * detune)) / sr) % 1.0;

env = if(gate > 0.5, env + (1.0 - env) * 0.005, env * 0.9990);
chiffEnv = if(gate > 0.5, chiffEnv * 0.994 + (1.0 - env) * 0.04, chiffEnv * 0.99);

ns = (ns * 16645.25 + 10139.04) % 65536.0;
noiseSig = (ns / 32768.0 - 1.0) * chiffEnv * chiff * 0.30;

ph1 = 6.2831853 * p1;
ph2 = 6.2831853 * p2;
stops = (sin(ph1) * 0.55 + sin(ph2) * 0.38) * principal + (sin(ph1 * 3.0) * 0.28 + sin(ph2 * 2.0) * 0.22 + sin(ph1 * 5.0) * 0.14) * mixture;

raw = (stops + noiseSig) * warmth;
lp = lp + 0.32 * (raw - lp);
sat = lp / (1.0 + abs(lp * 0.65));
out = clamp(sat * env * 0.78, -0.92, 0.92);
""",
    },
    {
        "slug": "waveguide-bell-carillon-synth",
        "title": "Waveguide Bell Carillon Synth",
        "description": "Inharmonic cast-bronze carillon bell synthesizer using five stretched modal partials, mallet strike exciter, and slow thermal shimmer.",
        "tags": ["bell", "carillon", "modal", "bronze", "percussive", "synth", "field"],
        "params": {"inharmonic": 0.65, "strike": 0.78, "decay": 0.68, "shimmer": 0.42, "warmth": 1.35},
        "code": """# Waveguide Bell Carillon Synth (Field Synth)
param float inharmonic = 0.65 [0.1, 1.0];
param float strike = 0.78 [0.2, 1.0];
param float decay = 0.68 [0.2, 1.0];
param float shimmer = 0.42 [0.0, 1.0];
param float warmth = 1.35 [0.8, 2.2];

state float p1 = 0; state float p2 = 0; state float p3 = 0;
state float lfo = 0; state float env = 0; state float lp = 0;

f0 = clamp(freq, 55.0, 2400.0);
lfo = (lfo + 0.85 / sr) % 1.0;
shimmerMod = 1.0 + 0.0025 * shimmer * sin(6.2831853 * lfo);

p1 = (p1 + f0 / sr) % 1.0;
p2 = (p2 + (f0 * (2.0 + 0.756 * inharmonic) * shimmerMod) / sr) % 1.0;
p3 = (p3 + (f0 * (3.0 + 2.404 * inharmonic)) / sr) % 1.0;

dec = clamp(0.9985 + 0.0012 * decay, 0.998, 0.9997);
env = if(gate > 0.5, env + (1.0 - env) * 0.025, env * dec);

ph1 = 6.2831853 * p1;
ph2 = 6.2831853 * p2;
ph3 = 6.2831853 * p3;
raw = (sin(ph1) * 0.55 + sin(ph2) * 0.35 + sin(ph3) * 0.25 + sin(ph2 * 2.0 + sin(ph3) * strike) * 0.18) * warmth;

lp = lp + clamp(0.18 + 0.45 * strike, 0.12, 0.72) * (raw - lp);
sat = lp / (1.0 + abs(lp * 0.70));
out = clamp(sat * env * 0.80, -0.92, 0.92);
""",
    },
]

# -------------------------------------------------------------
# 4. Field Effects Sources
# -------------------------------------------------------------
FX_ITEMS = [
    {
        "slug": "magnetic-tape-azimuth-fx",
        "title": "Magnetic Tape Azimuth FX",
        "description": "Reel-to-reel magnetic tape processor with capstan flutter, head-bump low-end resonance, oxide roll-off, and hysteresis saturation.",
        "tags": ["tape", "azimuth", "flutter", "saturation", "analog", "effect", "field"],
        "params": {"flutter": 0.48, "headBump": 0.56, "oxide": 0.62, "bias": 0.44, "mix": 0.68},
        "code": """# Magnetic Tape Azimuth FX (Field Effect)
param float flutter = 0.48 [0.0, 1.0];
param float headBump = 0.56 [0.0, 1.0];
param float oxide = 0.62 [0.1, 1.0];
param float bias = 0.44 [0.0, 0.85];
param float mix = 0.68 [0.0, 1.0];

state float a1 = 0; state float a2 = 0; state float a3 = 0; state float a4 = 0;
state float lp = 0; state float bump = 0; state float fb = 0;
state float lfo1 = 0; state float lfo2 = 0;

lfo1 = (lfo1 + 0.42 / sr) % 1.0;
lfo2 = (lfo2 + 3.70 / sr) % 1.0;
wob = (0.06 * sin(6.2831853 * lfo1) + 0.025 * sin(6.2831853 * lfo2)) * flutter;

g1 = clamp(0.45 + wob, -0.88, 0.88);
g2 = clamp(0.62 - wob, -0.88, 0.88);

src = in + fb * bias * 0.52;
y1 = -g1 * src + a1; a1 = src + g1 * y1;
y2 = -g2 * y1 + a2; a2 = y1 + g2 * y2;
y3 = -g1 * y2 + a3; a3 = y2 + g1 * y3;
y4 = -g2 * y3 + a4; a4 = y3 + g2 * y4;

# Oxide HF rolloff + magnetic head-bump low shelf
gOx = clamp(0.16 + 0.55 * (1.0 - oxide * 0.7), 0.10, 0.78);
lp = lp + gOx * (y4 - lp);
bump = bump + 0.022 * (lp - bump);
tape = lp + bump * headBump * 0.55;

# Asymmetric magnetic hysteresis saturation
sat = (tape + 0.14 * tape * tape) / (1.0 + abs(tape * 0.82));
fb = sat;
out = clamp((in * (1.0 - mix * 0.45) + sat * mix) * 0.76, -0.92, 0.92);
""",
    },
    {
        "slug": "shepard-barberpole-phaser-fx",
        "title": "Shepard Barberpole Phaser FX",
        "description": "Endless rising six-stage barberpole allpass phaser with crossfaded dual-phase sweep ramps, resonant feedback, and warm clipping.",
        "tags": ["phaser", "barberpole", "shepard", "allpass", "modulation", "effect", "field"],
        "params": {"rate": 0.42, "depth": 0.74, "feedback": 0.58, "warmth": 0.50, "mix": 0.65},
        "code": """# Shepard Barberpole Phaser FX (Field Effect)
param float rate = 0.42 [0.05, 1.0];
param float depth = 0.74 [0.1, 1.0];
param float feedback = 0.58 [0.0, 0.84];
param float warmth = 0.50 [0.0, 1.0];
param float mix = 0.65 [0.0, 1.0];

state float p1 = 0; state float p2 = 0.5;
state float a1 = 0; state float a2 = 0; state float a3 = 0;
state float b1 = 0; state float b2 = 0; state float b3 = 0;
state float fb = 0;

inc = (0.08 + 0.65 * rate) / sr;
p1 = (p1 + inc) % 1.0;
p2 = (p2 + inc) % 1.0;

# Hann crossfade windows for seamless endless sweep
w1 = 0.5 - 0.5 * cos(6.2831853 * p1);
w2 = 1.0 - w1;

cA = clamp(-0.78 + 1.56 * p1 * depth, -0.88, 0.88);
cB = clamp(-0.78 + 1.56 * p2 * depth, -0.88, 0.88);

src = in + fb * feedback;
xa1 = -cA * src + a1; a1 = src + cA * xa1;
xa2 = -cA * xa1 + a2; a2 = xa1 + cA * xa2;
xa3 = -cA * xa2 + a3; a3 = xa2 + cA * xa3;

xb1 = -cB * src + b1; b1 = src + cB * xb1;
xb2 = -cB * xb1 + b2; b2 = xb1 + cB * xb2;
xb3 = -cB * xb2 + b3; b3 = xb2 + cB * xb3;

phased = xa3 * w1 + xb3 * w2;
sat = phased / (1.0 + abs(phased * (0.45 + 0.55 * warmth)));
fb = sat;
out = clamp((in * (1.0 - mix * 0.42) + sat * mix) * 0.56, -0.92, 0.92);
""",
    },
]

# -------------------------------------------------------------
# 5. Field Pixel + Audio-Reactive WebGL Embeds
# -------------------------------------------------------------
PIXEL_ITEMS = [
    {
        "slug": "birefringent-calcite-lattice",
        "title": "Birefringent Calcite Lattice",
        "description": "Polarized optical crystallography showing dual-ray calcite birefringence, interference fringes, and stress-tensor rotation.",
        "embed_desc": "Audio-reactive polarized calcite birefringence and optical interference shader. Free to embed, made in Infinite by Naman Soni.",
        "tags": ["calcite", "birefringence", "optics", "crystal", "interference", "pixel", "shader"],
        "params": {"scale": 4.2, "split": 0.55, "fringes": 7.5},
        "code": """# Birefringent Calcite Lattice (Field Pixel)
param float scale = 4.2 [2.0, 8.0];
param float split = 0.55 [0.1, 1.0];
param float fringes = 7.5 [3.0, 14.0];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5) * scale;
ang = t * 0.18;
ca = cos(ang); sa = sin(ang);
q = vec2(p.x * ca - p.y * sa, p.x * sa + p.y * ca);

# Dual ordinary & extraordinary ray displacement
d = split * (0.14 + 0.05 * sin(t * 0.7));
r1 = length(fract(q + vec2(d, 0.0)) - 0.5);
r2 = length(fract(q - vec2(d, d * 0.5)) - 0.5);

# Rhombohedral lattice lines & optical path difference
grid = min(abs(fract(q.x + q.y * 0.35) - 0.5), abs(fract(q.y - q.x * 0.35) - 0.5));
edge = smoothstep(0.035, 0.008, grid);
opd = (r1 - r2) * fringes + sin(q.x * 2.1 - q.y * 1.7 + t * 0.9) * 1.6;

f1 = 0.5 + 0.5 * cos(opd);
f2 = 0.5 + 0.5 * cos(opd + 2.094);
f3 = 0.5 + 0.5 * cos(opd + 4.188);

obsidian = vec3(0.078, 0.094, 0.141);
cobalt = vec3(0.310, 0.498, 0.659);
amber = vec3(0.847, 0.608, 0.235);
ivory = vec3(0.902, 0.871, 0.784);
garnet = vec3(0.545, 0.243, 0.212);

rgb = mix(obsidian, cobalt, f1 * 0.75);
rgb = mix(rgb, amber, f2 * 0.68);
rgb = mix(rgb, garnet, f3 * 0.45);
rgb = mix(rgb, ivory, edge * 0.85);
vig = 1.0 - 0.30 * dot(uv - 0.5, uv - 0.5);
col = clamp(rgb * vig, 0.0, 1.0);
""",
        "glsl_frag": """
      precision highp float;
      uniform vec2 res;
      uniform float t;
      uniform float aspect;
      uniform float audio_bass;
      uniform float audio_mid;
      uniform float audio_high;

      void main() {
        vec2 uv = gl_FragCoord.xy / res;
        vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5) * (4.2 + audio_bass * 0.8);
        float ang = t * 0.18 + audio_mid * 0.35;
        float ca = cos(ang), sa = sin(ang);
        vec2 q = vec2(p.x * ca - p.y * sa, p.x * sa + p.y * ca);

        float d = (0.55 + audio_bass * 0.3) * (0.14 + 0.05 * sin(t * 0.7));
        float r1 = length(fract(q + vec2(d, 0.0)) - 0.5);
        float r2 = length(fract(q - vec2(d, d * 0.5)) - 0.5);

        float grid = min(abs(fract(q.x + q.y * 0.35) - 0.5), abs(fract(q.y - q.x * 0.35) - 0.5));
        float edge = smoothstep(0.035, 0.008, grid);
        float opd = (r1 - r2) * (7.5 + audio_high * 4.0) + sin(q.x * 2.1 - q.y * 1.7 + t * 0.9) * 1.6;

        float f1 = 0.5 + 0.5 * cos(opd);
        float f2 = 0.5 + 0.5 * cos(opd + 2.094);
        float f3 = 0.5 + 0.5 * cos(opd + 4.188);

        vec3 obsidian = vec3(0.078, 0.094, 0.141);
        vec3 cobalt   = vec3(0.310, 0.498, 0.659);
        vec3 amber    = vec3(0.847, 0.608, 0.235);
        vec3 ivory    = vec3(0.902, 0.871, 0.784);
        vec3 garnet   = vec3(0.545, 0.243, 0.212);

        vec3 rgb = mix(obsidian, cobalt, f1 * 0.75);
        rgb = mix(rgb, amber, f2 * 0.68);
        rgb = mix(rgb, garnet, f3 * 0.45);
        rgb = mix(rgb, ivory, edge * (0.85 + audio_high * 0.15));
        float vig = 1.0 - 0.30 * dot(uv - 0.5, uv - 0.5);
        gl_FragColor = vec4(clamp(rgb * vig, 0.0, 1.0), 1.0);
      }
        """
    },
    {
        "slug": "heliostat-parabolic-caustics",
        "title": "Heliostat Parabolic Caustics",
        "description": "Concentrating solar heliostat mirror array casting crisp parabolic caustic beams across obsidian, cobalt, and warm gold.",
        "embed_desc": "Audio-reactive concentrating solar heliostat caustic beams shader. Free to embed, made in Infinite by Naman Soni.",
        "tags": ["heliostat", "caustics", "parabolic", "solar", "optics", "pixel", "shader"],
        "params": {"mirrors": 6.0, "focus": 1.35, "shimmer": 0.55},
        "code": """# Heliostat Parabolic Caustics (Field Pixel)
param float mirrors = 6.0 [3.0, 10.0];
param float focus = 1.35 [0.6, 2.2];
param float shimmer = 0.55 [0.0, 1.0];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5) * 2.4;
r = length(p);
a = atan2(p.y, p.x);

# Radial heliostat mirror sectors
sec = floor((a + 3.14159265) / (6.2831853 / mirrors));
aLocal = (a + 3.14159265) % (6.2831853 / mirrors) - (3.14159265 / mirrors);
seam = smoothstep(0.025, 0.006, abs(aLocal));

# Parabolic caustic envelope + secondary concentric rings
ring = abs(r * focus - 0.55 - 0.14 * cos(aLocal * 3.0 + t * 0.8 * shimmer + sec));
caustic = pow(clamp(1.0 - ring * 3.8, 0.0, 1.0), 2.4);
beam = exp(-abs(aLocal) * 9.0) * smoothstep(1.25, 0.12, r);
core = exp(-r * 3.6);

obsidian = vec3(0.071, 0.082, 0.118);
cobalt = vec3(0.306, 0.420, 0.541);
amber = vec3(0.851, 0.482, 0.220);
gold = vec3(0.949, 0.788, 0.490);
cream = vec3(0.918, 0.902, 0.863);

rgb = mix(obsidian, cobalt, clamp(beam * 0.85 + 0.15 * sin(r * 14.0 - t), 0.0, 1.0));
rgb = rgb + amber * caustic * 0.78;
rgb = rgb + gold * (core * 0.85 + caustic * beam * 0.65);
rgb = mix(rgb, cream, seam * 0.35 + core * 0.35);

vig = 1.0 - 0.28 * dot(uv - 0.5, uv - 0.5);
col = clamp(rgb * vig, 0.0, 1.0);
""",
        "glsl_frag": """
      precision highp float;
      uniform vec2 res;
      uniform float t;
      uniform float aspect;
      uniform float audio_bass;
      uniform float audio_mid;
      uniform float audio_high;

      void main() {
        vec2 uv = gl_FragCoord.xy / res;
        vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5) * 2.4;
        float r = length(p);
        float a = atan(p.y, p.x);

        float mirrors = 6.0;
        float secW = 6.2831853 / mirrors;
        float sec = floor((a + 3.14159265) / secW);
        float aLocal = mod(a + 3.14159265, secW) - secW * 0.5;
        float seam = smoothstep(0.025, 0.006, abs(aLocal));

        float focus = 1.35 + audio_bass * 0.45;
        float ring = abs(r * focus - 0.55 - 0.14 * cos(aLocal * 3.0 + t * 0.8 * 0.55 + sec + audio_mid * 1.4));
        float caustic = pow(clamp(1.0 - ring * 3.8, 0.0, 1.0), 2.4);
        float beam = exp(-abs(aLocal) * (9.0 - audio_high * 3.0)) * smoothstep(1.25, 0.12, r);
        float core = exp(-r * (3.6 - audio_bass * 1.1));

        vec3 obsidian = vec3(0.071, 0.082, 0.118);
        vec3 cobalt   = vec3(0.306, 0.420, 0.541);
        vec3 amber    = vec3(0.851, 0.482, 0.220);
        vec3 gold     = vec3(0.949, 0.788, 0.490);
        vec3 cream    = vec3(0.918, 0.902, 0.863);

        vec3 rgb = mix(obsidian, cobalt, clamp(beam * 0.85 + 0.15 * sin(r * 14.0 - t), 0.0, 1.0));
        rgb += amber * caustic * (0.78 + audio_mid * 0.35);
        rgb += gold * (core * 0.85 + caustic * beam * 0.65);
        rgb = mix(rgb, cream, seam * 0.35 + core * (0.35 + audio_high * 0.25));

        float vig = 1.0 - 0.28 * dot(uv - 0.5, uv - 0.5);
        gl_FragColor = vec4(clamp(rgb * vig, 0.0, 1.0), 1.0);
      }
        """
    },
]


def make_embed_html(it):
    return f"""<!DOCTYPE html>
<html lang="en">
<head>
  <meta charset="UTF-8">
  <meta name="viewport" content="width=device-width, initial-scale=1.0, viewport-fit=cover">
  <title>{it['title']}: audio-reactive visual | Infinite</title>
</head>
<body>
  <main>
    <canvas id="gl"></canvas>
  </main>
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

    let ctx, analyser, dataArray, audioActive = false;
    const btnAudio = document.getElementById("btn-audio");
    if (btnAudio) {{
      btnAudio.addEventListener("click", async () => {{
        if (!audioActive) {{
          try {{
            const stream = await navigator.mediaDevices.getUserMedia({{ audio: true }});
            ctx = new (window.AudioContext || window.webkitAudioContext)();
            const src = ctx.createMediaStreamSource(stream);
            analyser = ctx.createAnalyser();
            analyser.fftSize = 256;
            src.connect(analyser);
            dataArray = new Uint8Array(analyser.frequencyBinCount);
            audioActive = true;
            btnAudio.classList.add("on");
          }} catch (err) {{
            console.warn("Mic access denied:", err);
          }}
        }} else {{
          if (ctx) ctx.close();
          audioActive = false;
          btnAudio.classList.remove("on");
        }}
      }});
    }}

    const btnShare = document.getElementById("btn-share");
    if (btnShare) {{
      btnShare.addEventListener("click", () => {{
        if (navigator.share) {{
          navigator.share({{ title: "{it['title']}", url: window.location.href }}).catch(() => {{}});
        }} else if (navigator.clipboard) {{
          navigator.clipboard.writeText(window.location.href).catch(() => {{}});
        }}
      }});
    }}

    function render(now) {{
      const t = (now - start) * 0.001;
      if (audioActive && analyser) {{
        analyser.getByteFrequencyData(dataArray);
        let b = 0, m = 0, h = 0;
        for (let i = 0; i < 10; i++) b += dataArray[i];
        for (let i = 10; i < 40; i++) m += dataArray[i];
        for (let i = 40; i < 90; i++) h += dataArray[i];
        audioBass = b / (10 * 255);
        audioMid = m / (30 * 255);
        audioHigh = h / (50 * 255);
      }}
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

        frame_png = os.path.join(TMP_DIR, f"{slug}_frame.png")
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

    print("\n=== PACK 66 GATE REPORT ===")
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
