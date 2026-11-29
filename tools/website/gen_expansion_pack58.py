#!/usr/bin/env python3
"""Build and Gate Runner for Creative Expansion Pack 58.
Generates 10 items across the 5 core creative families:
1. Sketch 2D (Theme: suprematist_tectonics -> suprematist-diagonal-tectonic, chernikhov-axonometric-truss)
2. Sketch 3D (Theme: brise_soleil_monolith -> chandigarh-brise-soleil-3d, alvorada-parabolic-colonnade-3d)
3. Field Synth (Themes: helmholtz_bowed_cello, fm_bell_carillon -> helmholtz-bowed-cello-synth, fm-bell-carillon-synth)
4. Field Effects (Themes: tube_slew_saturator, bbd_ensemble_chorus -> tube-slew-saturator-fx, bbd-ensemble-chorus-fx)
5. Field Pixel & Embeds (Theme: photoelastic_birefringence -> photoelastic-stress-fringes, rayleigh-benard-convection)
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

TMP_DIR = "/tmp/pack58_build"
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
# 1. Sketch 2D Sources (Theme: suprematist_tectonics)
#    Palette from malevich_suprematist.jpg:
#    #F1EFE9 (chalk gesso), #162F78 (ultramarine), #E6A214 (cadmium ochre),
#    #0F7D4A (emerald beam), #DF2C22 (vermilion), #3B213E (aubergine), #141517 (carbon)
# -------------------------------------------------------------
SKETCH_2D_ITEMS = [
    {
        "slug": "suprematist-diagonal-tectonic",
        "title": "Suprematist Diagonal Tectonic",
        "description": "Kazimir Malevich-inspired tectonic composition of rotated ultramarine planes, aubergine anchor beams, and cadmium-ochre tension bars on chalky gesso.",
        "tags": ["suprematism", "malevich", "constructivism", "geometric", "tectonic", "procedural", "sketch"],
        "code": """// Suprematist Diagonal Tectonic - Infinite Library (Sketch 2D)
param("tilt", 0.56, 0.2, 1.1);
param("tension", 1.0, 0.4, 1.8);
param("grain", 650, 150, 1200);
param("drift", 0.15, 0.0, 0.6);

function draw(t) {
  // Warm chalky gesso canvas (#F1EFE9)
  background(0.945, 0.937, 0.914);
  const w = width;
  const h = height;
  const cx = w * 0.5;
  const cy = h * 0.5;
  const ph = t * drift;

  // Fine graphite drafting axes & subtle gesso stipple
  stroke(0.22, 0.21, 0.20, 0.16);
  strokeWeight(1.0);
  for (let i = 1; i <= 6; i++) {
    const x = (w * i) / 7;
    line(x, h * 0.06, x, h * 0.94);
    const y = (h * i) / 7;
    line(w * 0.06, y, w * 0.94, y);
  }
  noStroke();
  for (let i = 0; i < grain; i++) {
    const gx = ((i * 0.6180339887) % 1.0) * w;
    const gy = ((i * 0.3819660113 + sin(i * 11.3) * 0.02) % 1.0) * h;
    fill(0.45, 0.43, 0.39, 0.11);
    circle(gx, gy, 1.5);
  }

  // Horizontal aubergine anchor beam (#3B213E)
  push();
  translate(cx * 0.98, cy + h * 0.06);
  rotate(0.015 * sin(ph));
  fill(0.231, 0.129, 0.243);
  rect(-w * 0.33, -h * 0.045, w * 0.66, h * 0.09);
  pop();

  // Primary rotated ultramarine tectonic square (#162F78)
  push();
  translate(cx + w * 0.09, cy - h * 0.03);
  rotate(-tilt + 0.04 * sin(ph * 0.8));
  fill(0.086, 0.184, 0.471);
  rect(-w * 0.145, -w * 0.145, w * 0.29, w * 0.29);
  pop();

  // Emerald green diagonal girder (#0F7D4A)
  push();
  translate(cx - w * 0.16, cy - h * 0.16);
  rotate(-tilt + 0.06);
  fill(0.059, 0.490, 0.290);
  rect(-w * 0.052, -h * 0.18, w * 0.104, h * 0.36);
  pop();

  // Vermilion piercing needle & counterweight blocks (#DF2C22)
  push();
  translate(cx + w * 0.03, cy - h * 0.05);
  rotate(-tilt - 0.04);
  fill(0.875, 0.173, 0.133);
  rect(-w * 0.008, -h * 0.27 * tension, w * 0.016, h * 0.54 * tension);
  pop();

  // Carbon black flank bars (#141517)
  push();
  translate(cx - w * 0.28, cy - h * 0.24);
  rotate(-tilt + 0.05);
  fill(0.078, 0.082, 0.090);
  rect(-w * 0.022, -h * 0.12, w * 0.044, h * 0.24);
  rect(w * 0.045, -h * 0.17, w * 0.032, h * 0.09);
  pop();

  // Cadmium ochre harmonic cluster (#E6A214)
  push();
  translate(cx + w * 0.22, cy - h * 0.21);
  rotate(-tilt + 0.02);
  fill(0.902, 0.635, 0.078);
  rect(-w * 0.022, -h * 0.11, w * 0.044, h * 0.22);
  rect(w * 0.038, -h * 0.06, w * 0.036, h * 0.12);
  rect(-w * 0.065, h * 0.01, w * 0.028, h * 0.06);
  pop();

  // Lower vermilion & ochre dynamic counterpoint cluster
  push();
  translate(cx - w * 0.12, cy + h * 0.27);
  rotate(-tilt + 0.03);
  fill(0.875, 0.173, 0.133);
  rect(-w * 0.14, -h * 0.08, w * 0.06, h * 0.14);
  fill(0.902, 0.635, 0.078);
  rect(w * 0.04, -h * 0.09, w * 0.045, h * 0.22);
  fill(0.078, 0.082, 0.090);
  rect(-w * 0.02, -h * 0.05, w * 0.045, h * 0.16);
  pop();

  // Crisp drafting corner registration marks
  stroke(0.078, 0.082, 0.090, 0.65);
  strokeWeight(1.5);
  const m = w * 0.05;
  line(m, m, m + 22, m); line(m, m, m, m + 22);
  line(w - m, h - m, w - m - 22, h - m); line(w - m, h - m, w - m, h - m - 22);
}
""".strip()
    },
    {
        "slug": "chernikhov-axonometric-truss",
        "title": "Chernikhov Axonometric Truss",
        "description": "Yakov Chernikhov-inspired Constructivist architectural fantasy with cantilevered diagonal girders, riveted counterweight arcs, and vermilion-ochre trusswork.",
        "tags": ["constructivism", "chernikhov", "axonometric", "truss", "architecture", "procedural", "sketch"],
        "code": """// Chernikhov Axonometric Truss - Infinite Library (Sketch 2D)
param("bays", 7, 4, 12);
param("cantilever", 0.62, 0.3, 1.0);
param("angle", 0.46, 0.2, 0.85);
param("grain", 520, 100, 1000);

function draw(t) {
  // Architectural drafting vellum (#EDE9DF)
  background(0.929, 0.914, 0.875);
  const w = width;
  const h = height;
  const cx = w * 0.5;
  const cy = h * 0.52;

  // Fine blueprint-vellum drafting grid
  stroke(0.32, 0.34, 0.38, 0.18);
  strokeWeight(0.9);
  const step = w / 16;
  for (let i = 1; i < 16; i++) {
    line(i * step, h * 0.04, i * step, h * 0.96);
    line(w * 0.04, i * step, w * 0.96, i * step);
  }

  noStroke();
  for (let i = 0; i < grain; i++) {
    const gx = ((i * 0.7548776662) % 1.0) * w;
    const gy = ((i * 0.5698402910) % 1.0) * h;
    fill(0.25, 0.24, 0.22, 0.10);
    circle(gx, gy, 1.3);
  }

  // Heavy graphite base plinth & vertical tower spine (#1C1E22)
  fill(0.110, 0.118, 0.133);
  rect(w * 0.14, h * 0.78, w * 0.72, h * 0.065);
  rect(w * 0.26, h * 0.16, w * 0.075, h * 0.62);

  // Cadmium ochre cantilevered mass (#D98B16)
  fill(0.851, 0.545, 0.086);
  rect(w * 0.22, h * 0.44, w * 0.44 * cantilever + w * 0.18, h * 0.085);

  // Diagonal Constructivist girder with open truss bays
  push();
  translate(cx - w * 0.05, cy - h * 0.05);
  rotate(-angle + 0.04 * sin(t * 0.35));
  const span = w * 0.68;
  const th = h * 0.13;
  fill(0.110, 0.118, 0.133);
  rect(-span * 0.5, -th * 0.5, span, th * 0.18);
  rect(-span * 0.5, th * 0.32, span, th * 0.18);

  stroke(0.110, 0.118, 0.133);
  strokeWeight(3.2);
  const n = floor(bays);
  const bw = span / n;
  for (let i = 0; i < n; i++) {
    const x0 = -span * 0.5 + i * bw;
    const x1 = x0 + bw;
    line(x0, -th * 0.4, x1, th * 0.4);
    line(x0, th * 0.4, x1, -th * 0.4);
    line(x0, -th * 0.4, x0, th * 0.4);
  }
  noStroke();
  pop();

  // Vermilion counterweight discs & tension rod (#D62D20)
  fill(0.839, 0.176, 0.125);
  circle(w * 0.72, h * 0.26, w * 0.13);
  fill(0.929, 0.914, 0.875);
  circle(w * 0.72, h * 0.26, w * 0.05);

  fill(0.839, 0.176, 0.125);
  rect(w * 0.48, h * 0.13, w * 0.018, h * 0.66);

  // Steel-blue secondary crane arm (#224477)
  push();
  translate(w * 0.52, h * 0.32);
  rotate(0.28 - 0.03 * cos(t * 0.4));
  fill(0.133, 0.267, 0.467);
  rect(-w * 0.18, -h * 0.022, w * 0.46, h * 0.044);
  pop();

  // Fine technical dimension ticks
  stroke(0.839, 0.176, 0.125, 0.8);
  strokeWeight(1.5);
  line(w * 0.14, h * 0.88, w * 0.86, h * 0.88);
  for (let k = 0; k <= 8; k++) {
    const tx = w * 0.14 + (w * 0.72 * k) / 8;
    line(tx, h * 0.868, tx, h * 0.892);
  }
}
""".strip()
    }
]


# -------------------------------------------------------------
# 2. Sketch 3D Sources (Theme: brise_soleil_monolith)
#    Palette from chandigarh_brise_soleil.jpg & alvorada_brasilia.jpg:
#    Warm travertine/concrete (#E0CBA8, #B89A74), shadow concrete (#4A3E32),
#    Brasilia white marble (#ECE9E2), turquoise glass (#5FA4A0)
# -------------------------------------------------------------
SKETCH_3D_ITEMS = [
    {
        "slug": "chandigarh-brise-soleil-3d",
        "title": "Chandigarh Brise Soleil 3D",
        "description": "Le Corbusier-inspired concrete brise-soleil facade with deep coffered sun-breaker grid cells, sweeping parabolic canopy roof, and shadow piers.",
        "tags": ["brutalism", "corbusier", "chandigarh", "architecture", "concrete", "3d", "sketch3d"],
        "code": """// Chandigarh Brise Soleil 3D - Infinite Library (Sketch 3D)
param("cols", 9, 5, 13);
param("rows", 4, 2, 6);
param("canopy_lift", 0.32, 0.1, 0.6);

function draw(t) {
  push();
  rotateY(-0.36 + 0.08 * sin(t * 0.25));
  rotateX(0.14);

  // Dark reflecting pool plinth
  push();
  translate(0, -1.05, 0);
  fill(0.14, 0.22, 0.24);
  box(3.8, 0.08, 2.4);
  pop();

  // Rear sun-drenched concrete facade wall
  push();
  translate(-0.1, -0.15, -0.35);
  fill(0.56, 0.47, 0.37);
  box(2.7, 1.55, 0.14);
  pop();

  // Deep brise-soleil sun-breaker grid cells
  const cCount = floor(cols);
  const rCount = floor(rows);
  const spanW = 2.55;
  const spanH = 1.35;
  const cw = spanW / cCount;
  const rh = spanH / rCount;

  // Vertical fins
  for (let i = 0; i <= cCount; i++) {
    const x = -0.1 - spanW * 0.5 + i * cw;
    push();
    translate(x, -0.15, -0.08);
    fill(0.86, 0.78, 0.64);
    box(0.055, spanH + 0.06, 0.48);
    pop();
  }

  // Horizontal sun-breaker shelves
  for (let j = 0; j <= rCount; j++) {
    const y = -0.15 - spanH * 0.5 + j * rh;
    push();
    translate(-0.1, y, -0.08);
    fill(0.82, 0.73, 0.58);
    box(spanW + 0.06, 0.055, 0.48);
    pop();
  }

  // Sculptural parabolic canopy roof (Chandigarh Assembly portico)
  const segs = 18;
  for (let k = 0; k < segs; k++) {
    const u = k / (segs - 1) - 0.5;
    const x = 0.65 + u * 1.5;
    const y = 0.62 + canopy_lift * (u * u * 3.8);
    const tilt = atan2(canopy_lift * u * 7.6, 1.5);
    push();
    translate(x, y, 0.35);
    rotateZ(tilt);
    fill(0.88, 0.80, 0.67);
    box(0.14, 0.09, 1.25);
    pop();
  }

  // Massive sculptural concrete piers supporting the canopy
  for (let p = 0; p < 3; p++) {
    push();
    translate(0.15 + p * 0.52, -0.18, 0.35);
    fill(0.75, 0.66, 0.54);
    box(0.11, 1.65, 0.62);
    pop();
  }
  pop();
}
""".strip()
    },
    {
        "slug": "alvorada-parabolic-colonnade-3d",
        "title": "Alvorada Parabolic Colonnade 3D",
        "description": "Oscar Niemeyer-inspired Palacio da Alvorada colonnade with sculpted inverted parabolic marble arches over a dark pool and glass louver wall.",
        "tags": ["niemeyer", "brasilia", "colonnade", "arches", "modernism", "3d", "sketch3d"],
        "code": """// Alvorada Parabolic Colonnade 3D - Infinite Library (Sketch 3D)
param("arches", 5, 3, 7);
param("louver_count", 28, 12, 42);
param("arch_span", 0.68, 0.45, 0.9);

function draw(t) {
  push();
  rotateY(0.28 + 0.1 * sin(t * 0.22));
  rotateX(0.12);

  // Dark slate reflecting basin
  push();
  translate(0, -0.92, 0.2);
  fill(0.13, 0.24, 0.27);
  box(3.8, 0.08, 2.2);
  pop();

  // Horizontal marble podium slab
  push();
  translate(0, -0.68, 0.0);
  fill(0.89, 0.87, 0.83);
  box(3.4, 0.10, 1.15);
  pop();

  // Recessed turquoise-tinted glass curtain & vertical brise louvers
  const nL = floor(louver_count);
  push();
  translate(0, 0.05, -0.34);
  fill(0.32, 0.56, 0.56);
  box(3.15, 1.32, 0.06);
  pop();

  for (let i = 0; i < nL; i++) {
    const lx = -1.52 + (i / (nL - 1)) * 3.04;
    push();
    translate(lx, 0.05, -0.26);
    rotateY(0.35);
    fill(0.68, 0.82, 0.80);
    box(0.03, 1.30, 0.09);
    pop();
  }

  // Sculpted Niemeyer parabolic arch colonnade piers
  const nA = floor(arches);
  const totalW = nA * arch_span;
  for (let a = 0; a <= nA; a++) {
    const px = -totalW * 0.5 + a * arch_span;
    const steps = 10;
    for (let s = 0; s < steps; s++) {
      const u = s / (steps - 1);
      const y = -0.60 + u * 1.38;
      // Tapered concave silhouette
      const wTop = 0.08 + 0.34 * pow(1.0 - u, 2.2);
      push();
      translate(px, y, 0.32);
      fill(0.93, 0.92, 0.89);
      box(wTop, 0.16, 0.16);
      pop();
    }
  }

  // Upper floating roof fascia
  push();
  translate(0, 0.80, 0.02);
  fill(0.94, 0.93, 0.90);
  box(totalW + 0.35, 0.11, 1.05);
  pop();
  pop();
}
""".strip()
    }
]


# -------------------------------------------------------------
# 3. Field Synth Sources
# -------------------------------------------------------------
SYNTH_ITEMS = [
    {
        "slug": "helmholtz-bowed-cello-synth",
        "title": "Helmholtz Bowed Cello Synth",
        "description": "Physical-inspired bowed cello synthesizer with stick-slip rosin friction excitation, harmonic string waveguide, and woody bridge/body formant resonances.",
        "code": """param float bowPressure = 0.62 [0.15, 1.0];
param float bowPos = 0.24 [0.08, 0.48];
param float bodyHz = 460.0 [220.0, 1400.0];
param float dampHz = 2800.0 [800.0, 7000.0];
param float release = 0.9994 [0.996, 0.9998];
state float p1 = 0; state float env = 0; state float lp1 = 0; state float bp1 = 0; state float vib = 0;

env = if(gate > 0.5, env + (1.0 - env) * 0.0045, env * release);
vib = (vib + 5.2 / sr) % 1.0;
f0 = clamp(freq * (1.0 + 0.0045 * sin(6.2831853 * vib) * env), 55.0, 1800.0);
p1 = (p1 + f0 / sr) % 1.0;

# Helmholtz sawtooth + bow-position comb cancellation + stick-slip rosin nonlinearity
saw = 1.0 - 2.0 * p1;
pComb = (p1 + bowPos) % 1.0;
sawComb = 1.0 - 2.0 * pComb;
slip = (saw - sawComb * 0.55) * (0.7 + 0.8 * bowPressure);
rosin = slip / (1.0 + abs(slip * 1.4));

# String damping & cello body formant
gDamp = clamp(2.0 * sin(3.14159265 * dampHz / sr), 0.04, 0.86);
lp1 = lp1 + gDamp * (rosin * env - lp1);

gBody = clamp(2.0 * sin(3.14159265 * bodyHz / sr), 0.03, 0.72);
bp1 = bp1 + gBody * (lp1 - bp1);

drv = (lp1 * 0.65 + (lp1 - bp1) * 0.65) * 1.45;
out = (drv / (1.0 + abs(drv))) * 0.74;
""",
        "params": {
            "bowPressure": 0.62,
            "bowPos": 0.24,
            "bodyHz": 460.0,
            "dampHz": 2800.0,
            "release": 0.9994
        }
    },
    {
        "slug": "fm-bell-carillon-synth",
        "title": "FM Bell Carillon Synth",
        "description": "Four-operator phase-modulated metallic carillon synthesizer with inharmonic partial ratios, exponential modulation index decay, and stereo chorus shimmer.",
        "code": """param float modIndex = 2.6 [0.2, 6.0];
param float ratioA = 1.414 [0.5, 4.0];
param float ratioB = 2.756 [1.0, 6.0];
param float shimmer = 0.38 [0.0, 1.0];
param float decay = 0.9994 [0.996, 0.9998];
state float pC = 0; state float pM1 = 0; state float pM2 = 0; state float pD = 0;
state float env = 0; state float idxEnv = 0; state float prevGate = 0;

trig = if(gate > 0.5, if(prevGate < 0.5, 1.0, 0.0), 0.0);
prevGate = gate;
idxEnv = if(trig > 0.5, 1.0, idxEnv * 0.9992);
env = if(gate > 0.5, env + (1.0 - env) * 0.22, env * decay);

f0 = clamp(freq, 60.0, 2400.0);
pC = (pC + f0 / sr) % 1.0;
pM1 = (pM1 + (f0 * ratioA) / sr) % 1.0;
pM2 = (pM2 + (f0 * ratioB) / sr) % 1.0;
pD = (pD + (f0 * 1.0035) / sr) % 1.0;

m1 = sin(6.2831853 * pM1) * modIndex * idxEnv;
m2 = sin(6.2831853 * pM2) * (modIndex * 0.45) * idxEnv * idxEnv;
car1 = sin(6.2831853 * pC + m1 + m2);
car2 = sin(6.2831853 * pD + m1 * 0.85) * shimmer;

sig = (car1 + car2 * 0.55) * env;
drv = sig * 1.25;
out = (drv / (1.0 + abs(drv))) * 0.68;
""",
        "params": {
            "modIndex": 2.6,
            "ratioA": 1.414,
            "ratioB": 2.756,
            "shimmer": 0.38,
            "decay": 0.9994
        }
    }
]


# -------------------------------------------------------------
# 4. Field Effects Sources
# -------------------------------------------------------------
FX_ITEMS = [
    {
        "slug": "tube-slew-saturator-fx",
        "title": "Tube Slew Saturator FX",
        "description": "Asymmetric vacuum-tube triode saturator with transformer slew-rate limiting, dynamic bias drift, and passive Baxandall warmth.",
        "code": """param float drive = 2.4 [0.8, 5.5];
param float bias = 0.22 [0.0, 0.55];
param float slewHz = 3600.0 [800.0, 9000.0];
param float warmth = 0.48 [0.0, 1.0];
param float mix = 0.78 [0.0, 1.0];
state float lpSlew = 0; state float lpWarm = 0; state float dcBlock = 0; state float prevX = 0;

# Transformer slew-rate limiting + asymmetric triode bias
gSlew = clamp(2.0 * sin(3.14159265 * slewHz / sr), 0.04, 0.92);
lpSlew = lpSlew + gSlew * (in - lpSlew);

x = lpSlew * drive + bias;
tube = x / (1.0 + abs(x * 0.92));

# DC blocker after asymmetric bias
dc = tube - prevX + 0.995 * dcBlock;
prevX = tube;
dcBlock = dc;

# Passive low-shelf warmth
gW = clamp(2.0 * sin(3.14159265 * 420.0 / sr), 0.01, 0.35);
lpWarm = lpWarm + gW * (dc - lpWarm);
shaped = dc + lpWarm * warmth * 0.65;

out = (in * (1.0 - mix) + shaped * mix) * 0.55;
""",
        "params": {
            "drive": 2.4,
            "bias": 0.22,
            "slewHz": 3600.0,
            "warmth": 0.48,
            "mix": 0.78
        }
    },
    {
        "slug": "bbd-ensemble-chorus-fx",
        "title": "BBD Ensemble Chorus FX",
        "description": "Three-phase 120-degree LFO Bucket-Brigade Device string-ensemble chorus with staggered allpass dispersion and dark analog rolloff.",
        "code": """param float rateHz = 0.85 [0.15, 4.5];
param float depth = 0.64 [0.1, 0.92];
param float toneHz = 3400.0 [900.0, 7800.0];
param float feedback = 0.32 [0.0, 0.72];
param float mix = 0.68 [0.0, 1.0];
state float lfo = 0; state float fb = 0; state float lp1 = 0;
state float ap1 = 0; state float ap2 = 0; state float ap3 = 0;

lfo = (lfo + rateHz / sr) % 1.0;
ph = 6.2831853 * lfo;

# Three 120-degree offset Bucket-Brigade modulation taps
c1 = 0.35 + 0.42 * depth * sin(ph);
c2 = 0.35 + 0.42 * depth * sin(ph + 2.0943951);
c3 = 0.35 + 0.42 * depth * sin(ph + 4.1887902);

src = in + fb * feedback;
y1 = -c1 * src + ap1; ap1 = src + c1 * y1;
y2 = -c2 * src + ap2; ap2 = src + c2 * y2;
y3 = -c3 * src + ap3; ap3 = src + c3 * y3;

ens = (y1 + y2 + y3) * 0.38;
gT = clamp(2.0 * sin(3.14159265 * toneHz / sr), 0.04, 0.88);
lp1 = lp1 + gT * (ens - lp1);

drv = lp1 * 1.25;
sat = drv / (1.0 + abs(drv));
fb = sat;

out = (in * (1.0 - mix) + sat * mix) * 0.56;
""",
        "params": {
            "rateHz": 0.85,
            "depth": 0.64,
            "toneHz": 3400.0,
            "feedback": 0.32,
            "mix": 0.68
        }
    }
]


# -------------------------------------------------------------
# 5. Field Pixel & WebGL Embeds (Theme: photoelastic_birefringence)
#    Palette from birefringence_stress.jpg & photoelastic_stiffener.jpg:
#    Deep teal-olive (#124E58), golden ochre (#D89A1E), burnt sienna (#A83C12),
#    magenta-violet (#8E248C), dark extinction crosshairs
# -------------------------------------------------------------
PIXEL_ITEMS = [
    {
        "slug": "photoelastic-stress-fringes",
        "title": "Photoelastic Stress Fringes",
        "description": "Polarized-light birefringence interference through a stressed optical plate with dual point-load stress tensors, Michel-Levy spectral rings, and crossed-polarizer extinction.",
        "embed_desc": "Audio-reactive polarized-light birefringence with Michel-Levy spectral stress fringes and crossed-polarizer extinction.",
        "tags": ["photoelasticity", "birefringence", "optics", "polarizer", "interference", "shader", "pixel", "audioreactive"],
        "code": """# Photoelastic Stress Fringes (Field Pixel)
param float stress_load = 2.8 [1.0, 5.5];
param float plate_span = 0.28 [0.1, 0.45];
param float polar_angle = 0.25 [0.0, 3.14];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);

# Dual stress concentration poles (loaded stiffener endpoints)
s1 = vec2(-plate_span * cos(t * 0.25), -plate_span * sin(t * 0.25) * 0.4);
s2 = vec2(plate_span * cos(t * 0.25), plate_span * sin(t * 0.25) * 0.4);

d1 = length(p - s1) + 0.045;
d2 = length(p - s2) + 0.045;
dMid = length(p) + 0.09;

# Principal stress difference & optical phase retardation
retard = (1.0 / d1 + 1.0 / d2 - 0.85 / dMid) * stress_load;

# Michel-Levy birefringence interference spectrum
michel = vec3(0.5 + 0.5 * cos(retard * 3.14159 * 1.00 + 0.2), 0.5 + 0.5 * cos(retard * 3.14159 * 1.28 + 1.35), 0.5 + 0.5 * cos(retard * 3.14159 * 1.56 + 2.45));

# Crossed-polarizer isoclinic dark extinction brushes
ang = atan2(p.y, p.x) + polar_angle + 0.15 * sin(t * 0.4);
isoclinic = 0.35 + 0.65 * pow(sin(2.0 * ang), 2.0);

# Subtle circular optical lens vignette
lens = smoothstep(0.68, 0.18, length(p));
cDeep = vec3(0.055, 0.195, 0.220);
col = clamp(mix(cDeep, michel * isoclinic, lens * 0.92), 0.0, 1.0);
""",
        "params": {
            "stress_load": 2.8,
            "plate_span": 0.28,
            "polar_angle": 0.25
        },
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
      vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);

      float span = 0.28 + audio_bass * 0.08;
      vec2 s1 = vec2(-span * cos(t * 0.25), -span * sin(t * 0.25) * 0.4);
      vec2 s2 = vec2(span * cos(t * 0.25), span * sin(t * 0.25) * 0.4);

      float d1 = length(p - s1) + 0.045;
      float d2 = length(p - s2) + 0.045;
      float dMid = length(p) + 0.09;

      float stress = 2.8 + audio_mid * 1.4;
      float retard = (1.0 / d1 + 1.0 / d2 - 0.85 / dMid) * stress;

      vec3 michel = vec3(
        0.5 + 0.5 * cos(retard * 3.14159 * 1.00 + 0.2),
        0.5 + 0.5 * cos(retard * 3.14159 * 1.28 + 1.35),
        0.5 + 0.5 * cos(retard * 3.14159 * 1.56 + 2.45)
      );

      float ang = atan(p.y, p.x) + 0.25 + 0.15 * sin(t * 0.4) + audio_high * 0.45;
      float isoclinic = 0.35 + 0.65 * pow(sin(2.0 * ang), 2.0);

      float lens = smoothstep(0.68, 0.18, length(p));
      vec3 cDeep = vec3(0.055, 0.195, 0.220);
      vec3 col = mix(cDeep, michel * isoclinic, lens * 0.92);
      gl_FragColor = vec4(clamp(col, 0.0, 1.0), 1.0);
    }
"""
    },
    {
        "slug": "rayleigh-benard-convection",
        "title": "Rayleigh Benard Convection",
        "description": "Thermal Rayleigh-Benard fluid convection cells with domain-warped buoyancy plumes, rolling thermal vortices, and indigo-to-amber heat mapping.",
        "embed_desc": "Audio-reactive Rayleigh-Benard thermal convection cells with domain-warped buoyancy plumes and heat-flux gradients.",
        "tags": ["convection", "thermal", "fluid", "plumes", "physics", "shader", "pixel", "audioreactive"],
        "code": """# Rayleigh Benard Convection (Field Pixel)
param float cell_scale = 5.5 [2.0, 12.0];
param float buoyancy = 0.55 [0.1, 1.2];
param float heat_contrast = 1.25 [0.6, 2.0];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5) * cell_scale;

# Multi-stage domain-warped thermal convection rolls
q1 = vec2(sin(p.y * 1.3 + t * 0.45), cos(p.x * 1.3 - t * 0.38)) * buoyancy;
p1 = p + q1;
q2 = vec2(cos(p1.y * 2.1 - t * 0.62), sin(p1.x * 2.1 + t * 0.54)) * (buoyancy * 0.65);
p2 = p1 + q2;

# Cellular convection potential & ridge boundaries
cellA = sin(p2.x * 1.8) * cos(p2.y * 1.8);
cellB = sin((p2.x + p2.y) * 1.35 + t * 0.3) * cos((p2.x - p2.y) * 1.35);
temp = clamp((cellA * 0.6 + cellB * 0.4) * 0.5 * heat_contrast + 0.5, 0.0, 1.0);

# Thermal palette: deep indigo-teal sink -> warm ochre -> incandescent sienna
cCool = vec3(0.055, 0.135, 0.245);
cMid = vec3(0.140, 0.460, 0.490);
cWarm = vec3(0.890, 0.580, 0.140);
cHot = vec3(0.950, 0.290, 0.120);

c0 = mix(cCool, cMid, smoothstep(0.05, 0.42, temp));
c1 = mix(c0, cWarm, smoothstep(0.42, 0.74, temp));
col = clamp(mix(c1, cHot, smoothstep(0.74, 0.96, temp)), 0.0, 1.0);
""",
        "params": {
            "cell_scale": 5.5,
            "buoyancy": 0.55,
            "heat_contrast": 1.25
        },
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
      vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5) * 5.5;

      float buoy = 0.55 + audio_bass * 0.45;
      vec2 q1 = vec2(sin(p.y * 1.3 + t * 0.45), cos(p.x * 1.3 - t * 0.38)) * buoy;
      vec2 p1 = p + q1;
      vec2 q2 = vec2(cos(p1.y * 2.1 - t * 0.62), sin(p1.x * 2.1 + t * 0.54)) * (buoy * 0.65);
      vec2 p2 = p1 + q2;

      float cellA = sin(p2.x * 1.8) * cos(p2.y * 1.8);
      float cellB = sin((p2.x + p2.y) * 1.35 + t * 0.3 + audio_mid * 0.8) * cos((p2.x - p2.y) * 1.35);
      float contrast = 1.25 + audio_high * 0.55;
      float temp = clamp((cellA * 0.6 + cellB * 0.4) * 0.5 * contrast + 0.5, 0.0, 1.0);

      vec3 cCool = vec3(0.055, 0.135, 0.245);
      vec3 cMid = vec3(0.140, 0.460, 0.490);
      vec3 cWarm = vec3(0.890, 0.580, 0.140);
      vec3 cHot = vec3(0.950, 0.290, 0.120);

      vec3 c0 = mix(cCool, cMid, smoothstep(0.05, 0.42, temp));
      vec3 c1 = mix(c0, cWarm, smoothstep(0.42, 0.74, temp));
      vec3 col = mix(c1, cHot, smoothstep(0.74, 0.96, temp));
      gl_FragColor = vec4(clamp(col, 0.0, 1.0), 1.0);
    }
"""
    }
]


def make_embed_html(it):
    return f"""<!DOCTYPE html>
<html lang="en">
<head>
  <meta charset="UTF-8">
  <meta name="viewport" content="width=device-width, initial-scale=1.0">
  <title>{it['title']} | Infinite</title>
  <style>
    * {{ box-sizing: border-box; margin: 0; padding: 0; }}
    html, body {{ width: 100%; height: 100%; overflow: hidden; background: #151930; }}
    canvas {{ width: 100%; height: 100%; display: block; }}
  </style>
</head>
<body>
  <canvas id="gl"></canvas>
  <script>
    const canvas = document.getElementById("gl");
    const gl = canvas.getContext("webgl") || canvas.getContext("experimental-webgl");
    if (!gl) {{
      document.body.innerHTML = "webgl not supported";
      throw new Error("WebGL not supported");
    }}

    const vsSource = `
      attribute vec2 position;
      void main() {{
        gl_Position = vec4(position, 0.0, 1.0);
      }}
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
node 2 Synths Field Synth
  id synth
  pos 480 1024
  s code {escaped}
end
node 3 Utility Audio Out
  id speakers
  pos 900 1024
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
node 2 Synths Analog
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
                "tags": ["synth", "cello", "carillon", "fm", "bowed", "audio", "dsp"],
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
                "tags": ["effect", "tube", "saturator", "chorus", "bbd", "audio", "dsp"],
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
