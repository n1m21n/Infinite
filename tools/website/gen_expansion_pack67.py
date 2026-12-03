#!/usr/bin/env python3
"""Build and Gate Runner for Creative Expansion Pack 67.
Generates 10 items across the 5 core creative families:
1. Sketch 2D (shin-hanga-bokashi-nocturne, astrolabe-tympan-engraving)
2. Sketch 3D (armillary-ecliptic-orrery-3d, diagrid-concrete-coffer-3d)
3. Field Synth (clavinet-electrostatic-pluck-synth, hurdy-gurdy-sympathetic-drone-synth)
4. Field Effects (bbd-triple-ensemble-chorus-fx, vowel-formant-filterbank-fx)
5. Field Pixel & Embeds (soap-film-iridescent-shear, apollonian-gasket-fold)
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

TMP_DIR = "/tmp/pack67_build"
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
        "slug": "shin-hanga-bokashi-nocturne",
        "title": "Shin-Hanga Bokashi Nocturne",
        "description": "Hasui Kawase woodblock nocturne with Prussian-indigo bokashi sky wash, layered pine silhouettes, drifting mist bands, and a warm amber moon.",
        "tags": ["shinhanga", "ukiyoe", "woodblock", "bokashi", "nocturne", "japanese", "sketch"],
        "code": """// Shin-Hanga Bokashi Nocturne - Infinite Library (Sketch 2D)
param("mist", 0.55, 0.1, 1.0);
param("sway", 0.35, 0.0, 1.0);
param("moonY", 0.37, 0.22, 0.52);
param("grain", 0.45, 0.0, 1.0);

function draw(t) {
  // Warm cream washi mat (#EFE6D5)
  background(0.937, 0.902, 0.835);
  const w = width;
  const h = height;
  const pad = w * 0.068;
  const pw = w - pad * 2;
  const ph = h - pad * 2;

  // Bokashi sky wash (deep Prussian blue -> misty cerulean)
  noStroke();
  const bands = 42;
  for (let i = 0; i < bands; i++) {
    const u = i / bands;
    const r = 0.035 + u * 0.145;
    const g = 0.185 + u * 0.265;
    const b = 0.310 + u * 0.225;
    fill(r, g, b);
    rect(pad, pad + u * ph, pw, ph / bands + 1.5);
  }

  // Warm amber full moon (#F2B84B) with soft halo
  const mx = pad + pw * 0.63;
  const my = pad + ph * moonY;
  const mr = pw * 0.062;
  fill(0.949, 0.722, 0.294, 0.16);
  circle(mx, my, mr * 3.1);
  fill(0.949, 0.722, 0.294, 0.96);
  circle(mx, my, mr * 2.0);

  // Drifting diagonal mist ribbons across moon & sky
  for (let m = 0; m < 5; m++) {
    const baseY = pad + ph * (0.28 + m * 0.11);
    const shift = sin(t * 0.35 + m * 1.4) * 18.0 * sway;
    fill(0.76, 0.83, 0.84, 0.16 * mist + 0.04 * (m % 2));
    beginShape();
    vertex(pad, baseY + 14);
    vertex(pad + pw * 0.35 + shift, baseY - 12);
    vertex(pad + pw, baseY - 36);
    vertex(pad + pw, baseY - 10);
    vertex(pad + pw * 0.35 + shift, baseY + 14);
    vertex(pad, baseY + 38);
    endShape();
  }

  // Distant mountain ridge silhouette
  fill(0.065, 0.205, 0.265, 0.88);
  beginShape();
  vertex(pad, pad + ph);
  vertex(pad, pad + ph * 0.67);
  vertex(pad + pw * 0.22, pad + ph * 0.61);
  vertex(pad + pw * 0.48, pad + ph * 0.65);
  vertex(pad + pw * 0.76, pad + ph * 0.56);
  vertex(pad + pw, pad + ph * 0.62);
  vertex(pad + pw, pad + ph);
  endShape();

  // Hero leaning pine trunk & branches (#0D2228)
  const wind = sin(t * 0.8) * 6.0 * sway;
  fill(0.051, 0.133, 0.157);
  beginShape();
  vertex(pad + pw * 0.16, pad + ph * 0.88);
  vertex(pad + pw * 0.21, pad + ph * 0.88);
  vertex(pad + pw * 0.45 + wind * 0.4, pad + ph * 0.34);
  vertex(pad + pw * 0.49 + wind * 0.6, pad + ph * 0.18);
  vertex(pad + pw * 0.46 + wind * 0.6, pad + ph * 0.17);
  vertex(pad + pw * 0.38 + wind * 0.3, pad + ph * 0.42);
  endShape();

  // Secondary trunks
  stroke(0.051, 0.133, 0.157);
  strokeWeight(13);
  line(pad + pw * 0.12, pad + ph * 0.88, pad + pw * 0.17 + wind * 0.3, pad + ph * 0.44);
  strokeWeight(9);
  line(pad + pw * 0.27, pad + ph * 0.88, pad + pw * 0.29 + wind * 0.4, pad + ph * 0.48);

  // Scalloped woodblock pine needle clusters
  noStroke();
  const clusters = [
    [0.48, 0.19, 0.13], [0.36, 0.25, 0.11], [0.58, 0.27, 0.12],
    [0.24, 0.35, 0.11], [0.43, 0.36, 0.13], [0.64, 0.38, 0.11],
    [0.18, 0.47, 0.11], [0.52, 0.48, 0.12], [0.34, 0.56, 0.10],
    [0.14, 0.62, 0.10]
  ];
  for (let i = 0; i < clusters.length; i++) {
    const cx = pad + pw * clusters[i][0] + wind * (0.4 + 0.05 * i);
    const cy = pad + ph * clusters[i][1];
    const cr = pw * clusters[i][2];
    fill(0.045, 0.125, 0.148);
    ellipse(cx, cy, cr * 2.1, cr * 0.86);
    fill(0.075, 0.185, 0.205, 0.85);
    ellipse(cx - cr * 0.18, cy - cr * 0.12, cr * 1.35, cr * 0.52);
  }

  // Foreground dark terraced hill & thatched eaves with lit shoji window
  fill(0.055, 0.149, 0.173);
  beginShape();
  vertex(pad, pad + ph);
  vertex(pad, pad + ph * 0.82);
  vertex(pad + pw * 0.38, pad + ph * 0.79);
  vertex(pad + pw * 0.72, pad + ph * 0.81);
  vertex(pad + pw, pad + ph * 0.83);
  vertex(pad + pw, pad + ph);
  endShape();

  // Thatched roof silhouette at lower right
  fill(0.039, 0.102, 0.125);
  beginShape();
  vertex(pad + pw * 0.68, pad + ph * 0.80);
  vertex(pad + pw * 0.77, pad + ph * 0.67);
  vertex(pad + pw * 0.89, pad + ph * 0.67);
  vertex(pad + pw * 0.98, pad + ph * 0.80);
  endShape();
  rect(pad + pw * 0.73, pad + ph * 0.79, pw * 0.21, ph * 0.12);
  // Warm lit shoji pane
  fill(0.949, 0.757, 0.349);
  rect(pad + pw * 0.84, pad + ph * 0.82, pw * 0.022, ph * 0.045);

  // Keyblock frame & red hanko seal
  noFill();
  stroke(0.051, 0.118, 0.141);
  strokeWeight(3.0);
  rect(pad, pad, pw, ph);

  noStroke();
  fill(0.765, 0.212, 0.165);
  rect(pad + pw * 0.045, pad + ph * 0.89, pw * 0.036, pw * 0.052);
  stroke(0.937, 0.902, 0.835, 0.85);
  strokeWeight(1.5);
  line(pad + pw * 0.053, pad + ph * 0.905, pad + pw * 0.073, pad + ph * 0.905);
  line(pad + pw * 0.063, pad + ph * 0.905, pad + pw * 0.063, pad + ph * 0.932);

  // Subtle baren woodgrain texture lines
  if (grain > 0.05) {
    stroke(0.95, 0.92, 0.85, 0.045 * grain);
    strokeWeight(1.0);
    for (let y = pad + 8; y < pad + ph; y += 7) {
      line(pad, y, pad + pw, y);
    }
  }
}""",
    },
    {
        "slug": "astrolabe-tympan-engraving",
        "title": "Astrolabe Tympan Engraving",
        "description": "Engraved brass planispheric astrolabe tympan with stereographic almucantar arcs, eccentric ecliptic rete, and copperplate calibration ticks.",
        "tags": ["astrolabe", "cartography", "engraving", "brass", "astronomy", "geometry", "sketch"],
        "code": """// Astrolabe Tympan Engraving - Infinite Library (Sketch 2D)
param("reteSpin", 0.25, 0.0, 1.0);
param("arcs", 10, 5, 16);
param("tilt", 0.42, 0.2, 0.7);
param("ink", 0.82, 0.4, 1.0);

function draw(t) {
  // Aged parchment vellum ground (#E8DEC5)
  background(0.910, 0.871, 0.773);
  const w = width;
  const h = height;
  const cx = w * 0.5;
  const cy = h * 0.5;
  const R = w * 0.41;

  // Outer copperplate border
  noFill();
  stroke(0.137, 0.122, 0.106, 0.75 * ink);
  strokeWeight(2.0);
  rect(w * 0.055, h * 0.055, w * 0.89, h * 0.89);

  // Brass astrolabe mater disc
  noStroke();
  fill(0.765, 0.612, 0.306, 0.22);
  circle(cx, cy, R * 2.02);

  // Outer graduated limb rings
  noFill();
  stroke(0.137, 0.122, 0.106, 0.92 * ink);
  strokeWeight(2.6);
  circle(cx, cy, R * 2.0);
  strokeWeight(1.4);
  circle(cx, cy, R * 1.84);
  circle(cx, cy, R * 1.72);

  // 72 degree ticks around the limb
  for (let i = 0; i < 72; i++) {
    const a = (i / 72) * (PI * 2.0);
    const r0 = R * (i % 6 === 0 ? 0.86 : 0.92);
    const r1 = R;
    strokeWeight(i % 6 === 0 ? 2.0 : 1.0);
    stroke(0.137, 0.122, 0.106, 0.85 * ink);
    line(cx + cos(a) * r0, cy + sin(a) * r0, cx + cos(a) * r1, cy + sin(a) * r1);
  }

  // Meridian & horizon orthogonal axes
  stroke(0.231, 0.322, 0.400, 0.55 * ink);
  strokeWeight(1.3);
  line(cx - R * 0.86, cy, cx + R * 0.86, cy);
  line(cx, cy - R * 0.86, cx, cy + R * 0.86);

  // Stereographic almucantar altitude circles
  const nArcs = floor(arcs);
  noFill();
  for (let i = 1; i <= nArcs; i++) {
    const u = i / nArcs;
    const ry = cy - R * 0.38 * (1.0 - u) - R * 0.05;
    const rad = R * (0.14 + 0.68 * u);
    stroke(0.231, 0.322, 0.400, (0.35 + 0.35 * u) * ink);
    strokeWeight(i % 3 === 0 ? 1.6 : 0.9);
    circle(cx, ry, rad * 2.0);
  }

  // Unequal planetary hour arcs in lower hemisphere
  stroke(0.494, 0.169, 0.145, 0.48 * ink);
  strokeWeight(1.1);
  for (let k = -3; k <= 3; k++) {
    const ox = cx + k * R * 0.19;
    const oy = cy + R * 0.42;
    const ar = R * 0.425;
    beginShape();
    for (let s = 0; s <= 18; s++) {
      const a = PI * 1.12 + (s / 18) * (PI * 0.76);
      vertex(ox + cos(a) * ar, oy + sin(a) * ar);
    }
    endShape();
  }

  // Rotating eccentric ecliptic zodiac rete
  const spin = t * 0.18 * reteSpin;
  push();
  translate(cx, cy);
  rotate(spin);

  const ex = R * 0.16 * tilt;
  const ey = -R * 0.22 * tilt;
  const eR = R * 0.56;
  noFill();
  stroke(0.722, 0.537, 0.227, 0.95);
  strokeWeight(7.0);
  circle(ex, ey, eR * 2.0);
  stroke(0.137, 0.122, 0.106, 0.9 * ink);
  strokeWeight(1.6);
  circle(ex, ey, eR * 2.08);
  circle(ex, ey, eR * 1.92);

  // 12 zodiac divisions on the ecliptic ring
  for (let z = 0; z < 12; z++) {
    const za = (z / 12) * (PI * 2.0);
    line(ex + cos(za) * (eR * 0.92), ey + sin(za) * (eR * 0.92),
         ex + cos(za) * (eR * 1.08), ey + sin(za) * (eR * 1.08));
  }

  // Rete star-pointer daggers
  fill(0.494, 0.169, 0.145, 0.92);
  stroke(0.137, 0.122, 0.106, 0.85);
  strokeWeight(1.2);
  for (let s = 0; s < 6; s++) {
    const sa = (s / 6) * (PI * 2.0) + 0.35;
    const bx = ex + cos(sa) * eR;
    const by = ey + sin(sa) * eR;
    const tx = ex + cos(sa + 0.18) * (eR * 0.68);
    const ty = ey + sin(sa + 0.18) * (eR * 0.68);
    const nx = -sin(sa) * 7.0;
    const ny = cos(sa) * 7.0;
    triangle(bx - nx, by - ny, bx + nx, by + ny, tx, ty);
  }
  pop();

  // Rotating brass alidade rule & central pin
  push();
  translate(cx, cy);
  rotate(-spin * 0.65 - 0.52);
  fill(0.722, 0.537, 0.227, 0.90);
  stroke(0.137, 0.122, 0.106, 0.92);
  strokeWeight(1.8);
  rect(-R * 0.88, -8, R * 1.76, 16);
  // Central axis pin
  fill(0.494, 0.169, 0.145);
  circle(0, 0, 22);
  fill(0.910, 0.871, 0.773);
  circle(0, 0, 8);
  pop();

  // Suspension throne (kursi) at top
  fill(0.722, 0.537, 0.227, 0.88);
  stroke(0.137, 0.122, 0.106, 0.9);
  strokeWeight(2.0);
  triangle(cx - 34, cy - R, cx + 34, cy - R, cx, cy - R - 46);
  noFill();
  circle(cx, cy - R - 54, 18);
}""",
    },
]

# -------------------------------------------------------------
# 2. Sketch 3D Sources
# -------------------------------------------------------------
SKETCH_3D_ITEMS = [
    {
        "slug": "armillary-ecliptic-orrery-3d",
        "title": "Armillary Ecliptic Orrery 3D",
        "description": "Patinated bronze and burnished brass armillary sphere with tilted meridian, equatorial, and graduated ecliptic rings around a central sun.",
        "tags": ["armillary", "orrery", "brass", "astronomy", "kinetic", "3d", "sketch3d"],
        "code": """// Armillary Ecliptic Orrery 3D - Infinite Library (Sketch 3D)
param("spin", 0.38, 0.0, 1.5);
param("tilt", 0.41, 0.1, 0.8);
param("sizeScale", 1.0, 0.6, 1.5);

function draw(t) {
  scale(sizeScale);
  rotateY(t * 0.22 * spin);
  rotateX(0.28);

  // Burnished brass central sun sphere
  fill(0.86, 0.66, 0.24);
  sphere(0.28);

  // Polar axis spindle
  push();
  rotateZ(tilt);
  fill(0.26, 0.21, 0.16);
  cylinder(0.025, 2.35);

  // Outer meridian bronze ring (segmented torus arc)
  const segs = 32;
  const rMer = 1.12;
  for (let i = 0; i < segs; i++) {
    const a = (i / segs) * TAU;
    push();
    rotateZ(a);
    translate(rMer, 0, 0);
    fill(0.24, 0.19, 0.15);
    box(0.055, 0.24, 0.09);
    pop();
  }

  // Tilted equatorial brass ring
  push();
  rotateX(PI * 0.5);
  rotateY(t * 0.45 * spin);
  const rEq = 0.96;
  for (let i = 0; i < segs; i++) {
    const a = (i / segs) * TAU;
    push();
    rotateZ(a);
    translate(rEq, 0, 0);
    fill(0.78, 0.59, 0.22);
    box(0.045, 0.21, 0.075);
    pop();
  }
  pop();

  // Graduated ecliptic band with 12 zodiac blocks
  push();
  rotateX(PI * 0.5 + 0.41);
  rotateZ(t * -0.30 * spin);
  const rEc = 0.82;
  for (let i = 0; i < 24; i++) {
    const a = (i / 24) * TAU;
    push();
    rotateZ(a);
    translate(rEc, 0, 0);
    fill(i % 2 === 0 ? 0.82 : 0.34, i % 2 === 0 ? 0.63 : 0.26, i % 2 === 0 ? 0.25 : 0.18);
    box(0.04, 0.22, 0.14);
    pop();
  }
  pop();

  // Inner colure ring
  push();
  rotateY(PI * 0.5 + t * 0.28 * spin);
  const rCol = 0.66;
  for (let i = 0; i < 24; i++) {
    const a = (i / 24) * TAU;
    push();
    rotateZ(a);
    translate(rCol, 0, 0);
    fill(0.68, 0.52, 0.22);
    box(0.035, 0.18, 0.055);
    pop();
  }
  pop();

  // Three orbiting planetary nodes
  for (let p = 0; p < 3; p++) {
    const pr = 0.46 + p * 0.20;
    const pa = t * (0.85 - p * 0.22) * spin + p * 2.1;
    push();
    rotateY(pa);
    rotateX(0.35 * (p - 1));
    translate(pr, 0, 0);
    fill(p === 0 ? 0.22 : (p === 1 ? 0.85 : 0.90), p === 0 ? 0.38 : (p === 1 ? 0.42 : 0.86), p === 0 ? 0.58 : (p === 1 ? 0.24 : 0.78));
    sphere(0.065 + p * 0.015);
    pop();
  }

  pop();
}""",
    },
    {
        "slug": "diagrid-concrete-coffer-3d",
        "title": "Diagrid Concrete Coffer 3D",
        "description": "Brutalist board-formed concrete diagrid coffer vault with stepped diamond ribs, cantilevered piers, and a warm amber clerestory slit.",
        "tags": ["brutalist", "concrete", "diagrid", "coffer", "architecture", "3d", "sketch3d"],
        "code": """// Diagrid Concrete Coffer 3D - Infinite Library (Sketch 3D)
param("ribs", 6, 4, 9);
param("depth", 0.28, 0.12, 0.48);
param("drift", 0.30, 0.0, 1.0);

function draw(t) {
  rotateX(0.58 + sin(t * 0.35) * 0.06 * drift);
  rotateY(0.55 + t * 0.14 * drift);

  const n = floor(ribs);
  const span = 2.0;
  const step = span / n;

  // Backing concrete slab
  push();
  translate(0, 0, -depth * 0.55);
  fill(0.22, 0.19, 0.16);
  box(span + 0.18, span + 0.18, 0.10);
  pop();

  // Warm amber clerestory aperture slit
  push();
  translate(0, span * 0.56, -depth * 0.18);
  fill(0.86, 0.49, 0.22);
  box(span * 0.55, 0.12, 0.18);
  pop();

  // Diagrid coffer ribs (+45 deg and -45 deg)
  for (let d = -n + 1; d < n; d++) {
    const offset = d * step * 0.72;
    const len = span * 1.18 - abs(offset) * 0.85;
    if (len > 0.25) {
      push();
      rotateZ(PI * 0.25);
      translate(0, offset, 0);
      fill(0.56, 0.50, 0.43);
      box(len, 0.065, depth);
      pop();

      push();
      rotateZ(-PI * 0.25);
      translate(0, offset, 0);
      fill(0.49, 0.44, 0.37);
      box(len, 0.065, depth);
      pop();
    }
  }

  // Perimeter concrete ring beam
  const bOff = span * 0.52;
  fill(0.68, 0.62, 0.54);
  for (let s = 0; s < 4; s++) {
    push();
    rotateZ(s * PI * 0.5);
    translate(0, bOff, 0);
    box(span + 0.16, 0.12, depth * 1.18);
    pop();
  }

  // Four cantilevered concrete piers
  fill(0.38, 0.34, 0.29);
  for (let px = -1; px <= 1; px += 2) {
    for (let py = -1; py <= 1; py += 2) {
      push();
      translate(px * bOff, py * bOff, -0.58);
      box(0.18, 0.18, 1.05);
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
        "slug": "clavinet-electrostatic-pluck-synth",
        "title": "Clavinet Electrostatic Pluck Synth",
        "description": "Electrostatic clavinet synthesizer with asymmetric pulse-saw excitation, dual-stage wavefolder bite, damped body filter, and pickup saturation.",
        "tags": ["clavinet", "electrostatic", "funk", "wavefolder", "pluck", "synth", "field"],
        "params": {"bite": 0.64, "fold": 0.58, "damp": 0.48, "warmth": 0.72},
        "code": """# Clavinet Electrostatic Pluck Synth (Field Synth)
param float bite = 0.64 [0.1, 1.0];
param float fold = 0.58 [0.0, 1.0];
param float damp = 0.48 [0.1, 0.95];
param float warmth = 0.72 [0.2, 1.0];

state float p = 0; state float env = 0; state float lp = 0; state float pg = 0;

if (gate > 0.5 && pg <= 0.5) { env = 1.0; p = 0.0; }
pg = gate;
if (gate > 0.5) { env = env * (0.99985 - 0.00018 * damp); } else { env = env * 0.9992; }

p = (p + freq / sr) % 1.0;
raw = (2.0 * p - 1.0) * 0.55 + sin(6.2831853 * p * (1.0 + 2.0 * bite * env)) * 0.45;
drv = 1.0 + fold * (2.4 + 1.5 * env);
fld = sin(raw * drv) + 0.35 * sin(raw * drv * 2.1);

lp = lp + clamp(0.22 + 0.55 * env * bite, 0.14, 0.78) * (fld - lp);
sig = lp * warmth;
sat = sig / (1.0 + abs(sig * 0.65));
out = clamp(sat * (0.12 + 0.88 * env) * 0.85, -0.92, 0.92);
""",
    },
    {
        "slug": "hurdy-gurdy-sympathetic-drone-synth",
        "title": "Hurdy-Gurdy Sympathetic Drone Synth",
        "description": "Bowed-wheel hurdy-gurdy synthesizer with rosined saw chanterelle, sympathetic fifth bourdon, trompette bridge buzz, and spruce body formants.",
        "tags": ["hurdy-gurdy", "drone", "bowed", "sympathetic", "folk", "synth", "field"],
        "params": {"rosin": 0.56, "drone": 0.54, "buzz": 0.44, "warmth": 0.74},
        "code": """# Hurdy-Gurdy Sympathetic Drone Synth (Field Synth)
param float rosin = 0.56 [0.1, 1.0];
param float drone = 0.54 [0.0, 1.0];
param float buzz = 0.44 [0.0, 1.0];
param float warmth = 0.74 [0.2, 1.0];

state float p1 = 0; state float p2 = 0; state float lfo = 0;
state float env = 0; state float lp = 0;

if (gate > 0.5) { env = env + 0.008 * (1.0 - env); } else { env = env * 0.998; }
lfo = (lfo + 4.8 / sr) % 1.0;
jit = 1.0 + 0.004 * sin(6.2831853 * lfo) * rosin;

p1 = (p1 + freq * jit / sr) % 1.0;
p2 = (p2 + freq * 0.5 / sr) % 1.0;

chan = (2.0 * p1 - 1.0) * 0.62 + sin(12.56637 * p1) * 0.25;
brdn = (2.0 * p2 - 1.0) * 0.52 + sin(6.2831853 * p2 * 1.5) * 0.35;
tromp = sin((2.0 * p2 - 1.0) * (2.5 + 3.2 * buzz)) * 0.36 * buzz;

raw = (chan + brdn * drone * 0.72 + tromp) * warmth;
lp = lp + 0.28 * (raw - lp);
sat = lp / (1.0 + abs(lp * 0.72));
out = clamp(sat * env * 0.78, -0.92, 0.92);
""",
    },
]

# -------------------------------------------------------------
# 4. Field Effects Sources
# -------------------------------------------------------------
FX_ITEMS = [
    {
        "slug": "bbd-triple-ensemble-chorus-fx",
        "title": "BBD Triple Ensemble Chorus FX",
        "description": "Three-phase quadrature bucket-brigade ensemble chorus using cross-phased allpass dispersion stages, warm BBD rolloff, and soft saturation.",
        "tags": ["bbd", "chorus", "ensemble", "quadrature", "analog", "effect", "field"],
        "params": {"rate": 0.44, "depth": 0.68, "tone": 0.62, "mix": 0.66},
        "code": """# BBD Triple Ensemble Chorus FX (Field Effect)
param float rate = 0.44 [0.05, 1.0];
param float depth = 0.68 [0.1, 1.0];
param float tone = 0.62 [0.1, 1.0];
param float mix = 0.66 [0.0, 1.0];

state float lfo = 0;
state float a1 = 0; state float b1 = 0; state float c1 = 0;
state float lp = 0;

lfo = (lfo + (0.25 + 1.45 * rate) / sr) % 1.0;
ph = 6.2831853 * lfo;

gA = clamp(0.35 + 0.42 * depth * sin(ph), -0.86, 0.86);
gB = clamp(0.35 + 0.42 * depth * sin(ph + 2.094395), -0.86, 0.86);
gC = clamp(0.35 + 0.42 * depth * sin(ph + 4.188790), -0.86, 0.86);

yA = -gA * in + a1; a1 = in + gA * yA;
yB = -gB * in + b1; b1 = in + gB * yB;
yC = -gC * in + c1; c1 = in + gC * yC;

ens = (yA + yB + yC) * 0.42;
lp = lp + clamp(0.18 + 0.58 * tone, 0.10, 0.82) * (ens - lp);
sat = lp / (1.0 + abs(lp * 0.72));
out = clamp((in * (1.0 - mix * 0.45) + sat * mix) * 0.74, -0.92, 0.92);
""",
    },
    {
        "slug": "vowel-formant-filterbank-fx",
        "title": "Vowel Formant Filterbank FX",
        "description": "Parallel three-band vocal formant filterbank morphing smoothly across vowel resonances with resonant Q control and tube warmth.",
        "tags": ["formant", "vowel", "filterbank", "vocal", "resonant", "effect", "field"],
        "params": {"morph": 0.48, "rate": 0.36, "res": 0.64, "mix": 0.72},
        "code": """# Vowel Formant Filterbank FX (Field Effect)
param float morph = 0.48 [0.0, 1.0];
param float rate = 0.36 [0.02, 1.0];
param float res = 0.64 [0.2, 0.92];
param float mix = 0.72 [0.0, 1.0];

state float lfo = 0;
state float lp1 = 0; state float bp1 = 0;
state float lp2 = 0; state float bp2 = 0;

lfo = (lfo + (0.12 + 0.75 * rate) / sr) % 1.0;
v = clamp(morph + 0.28 * sin(6.2831853 * lfo), 0.0, 1.0);
q = clamp(0.45 - 0.33 * res, 0.08, 0.50);

f1 = clamp(2.0 * sin(3.1415926 * (320.0 + 440.0 * v) / sr), 0.02, 0.42);
bp1 = bp1 + f1 * (in - lp1 - q * bp1); lp1 = lp1 + f1 * bp1;

f2 = clamp(2.0 * sin(3.1415926 * (900.0 + 1350.0 * (1.0 - v)) / sr), 0.04, 0.55);
bp2 = bp2 + f2 * (in - lp2 - q * bp2); lp2 = lp2 + f2 * bp2;

formant = bp1 * 0.58 + bp2 * 0.48;
sat = formant / (1.0 + abs(formant * 0.65));
out = clamp((in * (1.0 - mix * 0.42) + sat * mix) * 0.68, -0.92, 0.92);
""",
    },
]

# -------------------------------------------------------------
# 5. Field Pixel + Audio-Reactive WebGL Embeds
# -------------------------------------------------------------
PIXEL_ITEMS = [
    {
        "slug": "soap-film-iridescent-shear",
        "title": "Soap Film Iridescent Shear",
        "description": "Thin-film optical interference fringes across a sheared soap membrane with Newton-ring dispersion and specular rim sheen.",
        "embed_desc": "Audio-reactive thin-film soap-bubble optical interference shader. Free to embed, made in Infinite by Naman Soni.",
        "tags": ["soapfilm", "iridescent", "interference", "optics", "fluid", "pixel", "shader"],
        "params": {"shear": 2.4, "thickness": 5.2, "dispersion": 0.72},
        "code": """# Soap Film Iridescent Shear (Field Pixel)
param float shear = 2.4 [0.8, 5.0];
param float thickness = 5.2 [2.0, 10.0];
param float dispersion = 0.72 [0.2, 1.0];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5) * shear;
r = length(p);

w1 = sin(p.x * 2.3 + sin(p.y * 1.9 + t * 0.45) * 1.4);
w2 = cos(p.y * 2.7 - sin(p.x * 2.1 - t * 0.38) * 1.3);
q = p + vec2(w1, w2) * 0.48;

film = thickness * (0.55 + 0.45 * sin(q.x * 1.8 + q.y * 1.4 + t * 0.35)) + r * 2.2;
grad = abs(sin(q.x * 3.1 - q.y * 2.6 + t * 0.25));

irid = 0.5 + 0.5 * cos(film * 1.35 + vec3(0.0, 2.094, 4.188));
obsidian = vec3(0.055, 0.068, 0.095);
sheen = vec3(0.92, 0.95, 0.98) * pow(grad, 3.0) * 0.45;

mask = smoothstep(1.35, 0.15, r * 0.52);
rgb = mix(obsidian, irid * (0.45 + 0.55 * dispersion) + sheen, mask * 0.88 + 0.12);
col = clamp(rgb, 0.0, 1.0);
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
        vec2 uv = gl_FragCoord.xy / res.xy;
        vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5) * (2.4 + audio_bass * 0.6);
        float r = length(p);

        float w1 = sin(p.x * 2.3 + sin(p.y * 1.9 + t * 0.45 + audio_mid * 1.2) * 1.4);
        float w2 = cos(p.y * 2.7 - sin(p.x * 2.1 - t * 0.38) * 1.3);
        vec2 q = p + vec2(w1, w2) * (0.48 + audio_mid * 0.25);

        float film = (5.2 + audio_bass * 1.6) * (0.55 + 0.45 * sin(q.x * 1.8 + q.y * 1.4 + t * 0.35)) + r * 2.2;
        float grad = abs(sin(q.x * 3.1 - q.y * 2.6 + t * 0.25));

        vec3 irid = 0.5 + 0.5 * cos(film * 1.35 + vec3(0.0, 2.094, 4.188));
        vec3 obsidian = vec3(0.055, 0.068, 0.095);
        vec3 sheen = vec3(0.92, 0.95, 0.98) * pow(grad, 3.0) * (0.45 + audio_high * 0.45);

        float mask = smoothstep(1.35, 0.15, r * 0.52);
        vec3 rgb = mix(obsidian, irid * 0.85 + sheen, mask * 0.88 + 0.12);
        float vig = 1.0 - 0.25 * dot(uv - 0.5, uv - 0.5);
        gl_FragColor = vec4(clamp(rgb * vig, 0.0, 1.0), 1.0);
      }
        """
    },
    {
        "slug": "apollonian-gasket-fold",
        "title": "Apollonian Gasket Fold",
        "description": "Recursive Apollonian circle-inversion gasket in burnished brass and obsidian slate with gilded orbit-trap filaments.",
        "embed_desc": "Audio-reactive Apollonian circle-inversion gasket in burnished brass and obsidian slate. Free to embed, made in Infinite by Naman Soni.",
        "tags": ["apollonian", "gasket", "inversion", "brass", "fractal", "pixel", "shader"],
        "params": {"scale": 1.65, "fold": 1.15, "glow": 0.68},
        "code": """# Apollonian Gasket Fold (Field Pixel)
param float scale = 1.65 [0.8, 3.0];
param float fold = 1.15 [0.7, 1.6];
param float glow = 0.68 [0.2, 1.0];

px = (uv.x - 0.5) * aspect * scale;
py = (uv.y - 0.5) * scale;
shift = 0.12 * sin(t * 0.35);
trap = 100.0;

px = 2.0 * clamp(px, -fold, fold) - px; py = 2.0 * clamp(py, -fold, fold) - py;
inv = (1.32 + shift) / max(px * px + py * py, 0.18);
px = px * inv; py = py * inv; k = inv;
trap = min(trap, abs(sqrt(px * px + py * py) - 1.0));

px = 2.0 * clamp(px, -fold, fold) - px; py = 2.0 * clamp(py, -fold, fold) - py;
inv = (1.32 + shift) / max(px * px + py * py, 0.18);
px = px * inv; py = py * inv; k = k * inv;
trap = min(trap, abs(sqrt(px * px + py * py) - 1.0));

px = 2.0 * clamp(px, -fold, fold) - px; py = 2.0 * clamp(py, -fold, fold) - py;
inv = (1.32 + shift) / max(px * px + py * py, 0.18);
px = px * inv; py = py * inv; k = k * inv;
trap = min(trap, abs(sqrt(px * px + py * py) - 1.0));

px = 2.0 * clamp(px, -fold, fold) - px; py = 2.0 * clamp(py, -fold, fold) - py;
inv = (1.32 + shift) / max(px * px + py * py, 0.18);
px = px * inv; py = py * inv; k = k * inv;
trap = min(trap, abs(sqrt(px * px + py * py) - 1.0));

px = 2.0 * clamp(px, -fold, fold) - px; py = 2.0 * clamp(py, -fold, fold) - py;
inv = (1.32 + shift) / max(px * px + py * py, 0.18);
px = px * inv; py = py * inv; k = k * inv;
trap = min(trap, abs(sqrt(px * px + py * py) - 1.0));

edge = exp(-trap * 7.5) * glow;
body = clamp(k * 0.045, 0.0, 1.0);

obsidian = vec3(0.067, 0.071, 0.086);
slate = vec3(0.227, 0.294, 0.361);
brass = vec3(0.831, 0.647, 0.282);
ivory = vec3(0.949, 0.929, 0.886);

rgb = mix(obsidian, slate, body * 0.85);
rgb = mix(rgb, brass, clamp(edge * 1.15 + body * 0.42, 0.0, 1.0));
rgb = rgb + ivory * pow(edge, 2.2) * 0.65;
col = clamp(rgb, 0.0, 1.0);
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
        vec2 uv = gl_FragCoord.xy / res.xy;
        vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5) * (1.65 - audio_bass * 0.25);
        float k = 1.0;
        float trap = 100.0;
        float shift = 0.12 * sin(t * 0.35) + audio_mid * 0.14;
        float fold = 1.15 + audio_bass * 0.08;

        for (int i = 0; i < 8; i++) {
          p = 2.0 * clamp(p, -fold, fold) - p;
          float r2 = max(dot(p, p), 0.18);
          float inv = (1.32 + shift) / r2;
          p = p * inv;
          k = k * inv;
          trap = min(trap, abs(length(p) - 1.0));
        }

        float edge = exp(-trap * 9.0) * (0.68 + audio_high * 0.45);
        float body = clamp(log(1.0 + k) * 0.22, 0.0, 1.0);

        vec3 obsidian = vec3(0.067, 0.071, 0.086);
        vec3 slate = vec3(0.227, 0.294, 0.361);
        vec3 brass = vec3(0.831, 0.647, 0.282);
        vec3 ivory = vec3(0.949, 0.929, 0.886);

        vec3 rgb = mix(obsidian, slate, body * 0.85);
        rgb = mix(rgb, brass, clamp(edge * 1.15 + body * 0.35, 0.0, 1.0));
        rgb += ivory * pow(edge, 2.5) * 0.55;
        float vig = 1.0 - 0.26 * dot(uv - 0.5, uv - 0.5);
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
  id synth
  pos 360 1024
  f cutoff 1800
  f resonance 0.25
end
node 3 Audio Field Effect
  id fx
  pos 720 1024
  s code {escaped}
end
node 4 Utility Audio Out
  id speakers
  pos 1080 1024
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
note synth 0 notes
aud fx 0 synth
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

    print("\n=== PACK 67 GATE REPORT ===")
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
