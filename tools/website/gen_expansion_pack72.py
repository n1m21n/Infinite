#!/usr/bin/env python3
"""Build and Gate Runner for Creative Expansion Pack 72.
Generates 10 items across the 5 core creative families:
1. Sketch 2D (kuba-raffia-velvet, niello-silver-arabesque)
2. Sketch 3D (utzon-spherical-vault-3d, toyo-ito-tube-lattice-3d)
3. Field Synth (sarangi-bowed-sympathetic-synth, oberheim-sem-statevar-synth)
4. Field Effects (quantec-qrs-room-fx, boss-ce1-ensemble-fx)
5. Field Pixel & Embeds (cholesteric-liquid-crystal, ising-spin-coarsening)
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

TMP_DIR = "/tmp/pack72_build"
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
        "slug": "kuba-raffia-velvet",
        "title": "Kuba Raffia Velvet",
        "description": "Kuba Shoowa cut-pile raffia geometric textile with interlocking diamond lozenges, stepped herringbone bands, woven warp-weft threads, and frayed selvedge fringe.",
        "tags": ["kuba", "shoowa", "raffia", "textile", "geometric", "weaving", "sketch"],
        "code": """// Kuba Raffia Velvet - Infinite Library (Sketch 2D)
param("cells", 6, 4, 10);
param("fringe", 0.65, 0.0, 1.0);
param("weave", 0.72, 0.1, 1.0);
param("sway", 0.18, 0.0, 0.6);

function draw(t) {
  // Deep scorched-earth ground (#1A1410)
  background(0.102, 0.078, 0.063);
  const w = width;
  const h = height;
  const pad = w * 0.095;
  const innerW = w - pad * 2;
  const innerH = h - pad * 2;
  const cw = innerW / cells;
  const ch = innerH / cells;

  // Frayed raffia selvedge fringe along top and bottom borders
  if (fringe > 0.05) {
    strokeWeight(1.2);
    const nStrands = 120;
    for (let i = 0; i < nStrands; i++) {
      const u = i / (nStrands - 1);
      const bx = pad + u * innerW;
      const flutter = sin(t * sway * 2.0 + i * 0.73) * 4.5 * fringe;
      const len = (14 + ((i * 37) % 26)) * fringe;
      stroke(0.851, 0.667, 0.408, 0.42);
      line(bx, pad, bx + flutter, pad - len);
      line(bx, h - pad, bx - flutter, h - pad + len);
    }
  }

  // Subtle woven raffia base cloth bands
  noStroke();
  for (let r = 0; r < cells; r++) {
    for (let c = 0; c < cells; c++) {
      const x = pad + c * cw;
      const y = pad + r * ch;
      const parity = (r + c) % 2;
      if (parity === 0) {
        fill(0.24, 0.16, 0.10, 0.85);
      } else {
        fill(0.15, 0.10, 0.07, 0.90);
      }
      rect(x, y, cw + 0.5, ch + 0.5);
    }
  }

  // Fine warp and weft fiber grid
  strokeWeight(0.75);
  const fiberStep = 9;
  for (let x = pad; x <= w - pad; x += fiberStep) {
    stroke(0.851, 0.667, 0.408, 0.11 * weave);
    line(x, pad, x, h - pad);
  }
  for (let y = pad; y <= h - pad; y += fiberStep) {
    stroke(0.937, 0.886, 0.776, 0.09 * weave);
    line(pad, y, w - pad, y);
  }

  // Interlocking Shoowa diamond lozenges & stepped herringbone motifs
  for (let r = 0; r < cells; r++) {
    for (let c = 0; c < cells; c++) {
      const cx = pad + (c + 0.5) * cw;
      const cy = pad + (r + 0.5) * ch;
      const mode = (r * 3 + c * 5) % 4;
      const pulse = 1.0 + 0.03 * sin(t * sway * 2.5 + r + c);
      const rx = cw * 0.42 * pulse;
      const ry = ch * 0.42 * pulse;

      // Outer stepped diamond frame
      noFill();
      strokeWeight(2.2);
      stroke(0.851, 0.667, 0.408, 0.90);
      beginShape();
      vertex(cx, cy - ry);
      vertex(cx + rx, cy);
      vertex(cx, cy + ry);
      vertex(cx - rx, cy);
      vertex(cx, cy - ry);
      endShape();

      // Inner cut-pile fill & counter-chevron
      if (mode === 0 || mode === 2) {
        fill(0.431, 0.271, 0.169, 0.88);
        noStroke();
        beginShape();
        vertex(cx, cy - ry * 0.62);
        vertex(cx + rx * 0.62, cy);
        vertex(cx, cy + ry * 0.62);
        vertex(cx - rx * 0.62, cy);
        endShape();

        // Cream embroidery center eye
        stroke(0.937, 0.886, 0.776, 0.85);
        strokeWeight(1.5);
        noFill();
        beginShape();
        vertex(cx, cy - ry * 0.28);
        vertex(cx + rx * 0.28, cy);
        vertex(cx, cy + ry * 0.28);
        vertex(cx - rx * 0.28, cy);
        vertex(cx, cy - ry * 0.28);
        endShape();
      } else {
        // Stepped herringbone diagonal ribs
        strokeWeight(1.6);
        stroke(0.937, 0.886, 0.776, 0.72);
        for (let k = -2; k <= 2; k++) {
          const off = k * (rx * 0.22);
          line(cx - rx * 0.45, cy + off, cx, cy + off - ry * 0.22);
          line(cx, cy + off - ry * 0.22, cx + rx * 0.45, cy + off);
        }
      }

      // Corner stitch ticks
      strokeWeight(1.2);
      stroke(0.851, 0.667, 0.408, 0.55);
      const tLen = cw * 0.11;
      line(cx - cw * 0.46, cy - ch * 0.46, cx - cw * 0.46 + tLen, cy - ch * 0.46);
      line(cx + cw * 0.46, cy + ch * 0.46, cx + cw * 0.46 - tLen, cy + ch * 0.46);
    }
  }

  // Outer double selvedge border
  noFill();
  strokeWeight(2.5);
  stroke(0.851, 0.667, 0.408, 0.85);
  rect(pad, pad, innerW, innerH);
  strokeWeight(1.0);
  stroke(0.937, 0.886, 0.776, 0.45);
  rect(pad - 6, pad - 6, innerW + 12, innerH + 12);
}
""",
    },
    {
        "slug": "niello-silver-arabesque",
        "title": "Niello Silver Arabesque",
        "description": "Tula and Byzantine niello silver-inlay engraving with obsidian sulfide ground, 8-fold interlaced medallion scrollwork, burin cross-hatching, and gilded brass border.",
        "tags": ["niello", "silver", "engraving", "arabesque", "medallion", "filigree", "sketch"],
        "code": """// Niello Silver Arabesque - Infinite Library (Sketch 2D)
param("folds", 8, 6, 12);
param("hatch", 14, 6, 24);
param("scroll", 0.55, 0.1, 1.0);
param("drift", 0.12, 0.0, 0.5);

function draw(t) {
  // Obsidian sulfide niello ground (#0E0E10)
  background(0.055, 0.055, 0.063);
  const cx = width * 0.5;
  const cy = height * 0.5;
  const R = min(width, height) * 0.41;

  // Fine horizontal burin background ruling
  strokeWeight(0.65);
  stroke(0.784, 0.800, 0.816, 0.10);
  for (let y = height * 0.08; y <= height * 0.92; y += 8) {
    line(width * 0.08, y, width * 0.92, y);
  }

  // Gilded brass outer diptych frame (#B8933B)
  noFill();
  strokeWeight(3.0);
  stroke(0.722, 0.576, 0.231, 0.88);
  rect(width * 0.065, height * 0.065, width * 0.87, height * 0.87);
  strokeWeight(1.1);
  stroke(0.784, 0.800, 0.816, 0.55);
  rect(width * 0.08, height * 0.08, width * 0.84, height * 0.84);

  // Corner rosette studs
  const cOff = width * 0.08;
  const corners = [
    [cOff, cOff], [width - cOff, cOff],
    [width - cOff, height - cOff], [cOff, height - cOff]
  ];
  for (let i = 0; i < 4; i++) {
    const px = corners[i][0];
    const py = corners[i][1];
    fill(0.722, 0.576, 0.231, 0.9);
    noStroke();
    circle(px, py, 7);
    noFill();
    stroke(0.784, 0.800, 0.816, 0.75);
    strokeWeight(1.0);
    circle(px, py, 14);
  }

  translate(cx, cy);
  rotate(t * drift * 0.35);

  // Outer silver-inlaid ring & punched stipple beads
  noFill();
  strokeWeight(2.2);
  stroke(0.784, 0.800, 0.816, 0.88);
  circle(0, 0, R);
  strokeWeight(1.0);
  stroke(0.722, 0.576, 0.231, 0.75);
  circle(0, 0, R * 0.93);

  const nBeads = folds * 6;
  noStroke();
  fill(0.784, 0.800, 0.816, 0.82);
  for (let i = 0; i < nBeads; i++) {
    const a = (i / nBeads) * TAU;
    circle(cos(a) * R * 0.965, sin(a) * R * 0.965, 2.4);
  }

  // Primary engraved silver petals with burin hatching
  for (let f = 0; f < folds; f++) {
    const a0 = (f / folds) * TAU;
    push();
    rotate(a0);

    // Silver foliate arch
    noFill();
    strokeWeight(2.0);
    stroke(0.82, 0.84, 0.86, 0.92);
    beginShape();
    const nPts = 28;
    for (let k = 0; k <= nPts; k++) {
      const u = k / nPts;
      const ang = (u - 0.5) * (TAU / folds) * 0.86;
      const rad = R * (0.28 + 0.58 * sin(u * PI));
      vertex(cos(ang) * rad, sin(ang) * rad);
    }
    endShape();

    // Parallel burin shading lines inside each petal
    strokeWeight(0.9);
    stroke(0.65, 0.68, 0.72, 0.52);
    for (let hIdx = 1; hIdx < hatch; hIdx++) {
      const hu = hIdx / hatch;
      const rIn = R * (0.30 + 0.48 * hu);
      const span = (TAU / folds) * 0.35 * sin(hu * PI);
      line(cos(-span) * rIn, sin(-span) * rIn, cos(span) * rIn, sin(span) * rIn);
    }

    // Interlaced S-scroll tendril
    strokeWeight(1.5);
    stroke(0.722, 0.576, 0.231, 0.80);
    beginShape();
    for (let k = 0; k <= 24; k++) {
      const u = k / 24;
      const rS = R * (0.34 + u * 0.46);
      const th = sin(u * PI * 2.0) * 0.14 * scroll;
      vertex(cos(th) * rS, sin(th) * rS);
    }
    endShape();
    pop();
  }

  // Inner star polygon & burnished center boss
  noFill();
  strokeWeight(1.8);
  stroke(0.85, 0.87, 0.90, 0.92);
  beginShape();
  for (let i = 0; i <= folds * 2; i++) {
    const a = (i * TAU) / (folds * 2);
    const r = i % 2 === 0 ? R * 0.27 : R * 0.14;
    vertex(cos(a) * r, sin(a) * r);
  }
  endShape();

  fill(0.722, 0.576, 0.231, 0.90);
  noStroke();
  circle(0, 0, R * 0.065);
}
""",
    },
]

# -------------------------------------------------------------
# 2. Sketch 3D Sources
# -------------------------------------------------------------
SKETCH_3D_ITEMS = [
    {
        "slug": "utzon-spherical-vault-3d",
        "title": "Utzon Spherical Vault 3D",
        "description": "Jorn Utzon Sydney Opera House precast concrete spherical shell ribs with radiating fan arches, coffered soffits, bronze anchor lugs, and harbor light contrast.",
        "tags": ["utzon", "sydney", "concrete", "ribs", "shell", "architecture", "3d"],
        "code": """// Utzon Spherical Vault 3D - Infinite Library (Sketch 3D)
param("ribs", 11, 7, 17);
param("shells", 3, 2, 4);
param("spread", 0.95, 0.5, 1.4);

function draw(t) {
  const yaw = 0.35 + sin(t * 0.25) * 0.12;
  rotateY(yaw);
  rotateX(0.18);

  // Dark harbor podium plinth
  push();
  translate(0, -1.15, 0);
  fill(0.16, 0.18, 0.21);
  box(3.8, 0.16, 2.8);
  pop();

  // Nested spherical sail shells
  for (let s = 0; s < shells; s++) {
    const zBase = (s - (shells - 1) * 0.5) * 0.85;
    const scaleS = 1.0 - s * 0.14;

    push();
    translate(0, -0.95, zBase);

    // Pedestal convergence pier
    fill(0.32, 0.30, 0.27);
    box(0.42 * scaleS, 0.34, 0.34);

    // Radiating precast concrete fan ribs along spherical meridian
    for (let r = 0; r < ribs; r++) {
      const u = r / (ribs - 1);
      const fanAngle = (u - 0.5) * spread;
      const segs = 7;

      for (let k = 0; k < segs; k++) {
        const kv = (k + 0.5) / segs;
        const archR = 1.85 * scaleS * (0.88 + 0.14 * (1.0 - abs(u - 0.5) * 2.0));
        const theta = kv * 1.18;
        const px = sin(fanAngle) * archR * sin(theta) * 0.75;
        const py = archR * (1.0 - cos(theta)) * 1.12;
        const pz = cos(fanAngle) * archR * sin(theta) * 0.42;

        push();
        translate(px, py, pz);
        rotateZ(-fanAngle * 0.72);
        rotateX(-theta * 0.65);

        // Alternating warm glazed cream shell & cool shadowed concrete coffer
        const shade = 0.68 + 0.20 * kv - 0.08 * (r % 2);
        fill(shade * 0.96, shade * 0.94, shade * 0.89);
        box(0.11 * scaleS, 0.28 * scaleS, 0.08 + 0.04 * (1.0 - kv));
        pop();
      }

      // Bronze post-tension anchor lug at rib tip
      const tipTheta = 1.18;
      const archR = 1.85 * scaleS * (0.88 + 0.14 * (1.0 - abs(u - 0.5) * 2.0));
      push();
      translate(
        sin(fanAngle) * archR * sin(tipTheta) * 0.75,
        archR * (1.0 - cos(tipTheta)) * 1.12,
        cos(fanAngle) * archR * sin(tipTheta) * 0.42
      );
      fill(0.55, 0.44, 0.28);
      box(0.06, 0.06, 0.10);
      pop();
    }
    pop();
  }
}
""",
    },
    {
        "slug": "toyo-ito-tube-lattice-3d",
        "title": "Toyo Ito Tube Lattice 3D",
        "description": "Sendai Mediatheque steel-tube diagrid columns piercing cantilevered floor plates with bundled helical struts and crisp architectural mullions.",
        "tags": ["toyo-ito", "sendai", "mediatheque", "lattice", "tubes", "architecture", "3d"],
        "code": """// Toyo Ito Tube Lattice 3D - Infinite Library (Sketch 3D)
param("floors", 5, 3, 7);
param("tubes", 6, 4, 8);
param("twist", 0.42, 0.1, 0.9);

function draw(t) {
  rotateY(0.45 + t * 0.15);
  rotateX(0.22);

  const totalH = 1.85;
  const plateW = 2.05;
  const plateD = 1.55;

  // Thin cantilevered steel honeycomb floor plates
  for (let f = 0; f < floors; f++) {
    const y = -totalH * 0.5 + (f / (floors - 1)) * totalH;
    push();
    translate(0, y, 0);
    fill(0.78, 0.82, 0.85);
    box(plateW, 0.045, plateD);

    // Subtle glass curtain-wall perimeter mullions
    fill(0.32, 0.40, 0.45);
    box(plateW + 0.02, 0.02, 0.02);
    pop();
  }

  // Sculptural tubular lattice columns piercing the slabs
  const colPositions = [
    [-0.68, -0.40], [0.04, -0.44], [0.70, -0.34],
    [-0.62, 0.38],  [0.14, 0.42],  [0.68, 0.36]
  ];

  for (let c = 0; c < tubes && c < 6; c++) {
    const cx = colPositions[c][0];
    const cz = colPositions[c][1];
    const rad = (c % 2 === 0) ? 0.24 : 0.17;
    const nStruts = 8;
    const segs = 10;

    for (let s = 0; s < nStruts; s++) {
      const dir = (s % 2 === 0) ? 1.0 : -1.0;
      const baseA = (s / nStruts) * TAU;

      for (let k = 0; k < segs; k++) {
        const u = (k + 0.5) / segs;
        const y = -totalH * 0.5 + u * totalH;
        const ang = baseA + dir * u * twist * 3.14;
        const px = cx + cos(ang) * rad;
        const pz = cz + sin(ang) * rad;

        push();
        translate(px, y, pz);
        rotateY(-ang);
        rotateX(dir * 0.28);
        fill(0.88, 0.90, 0.92);
        box(0.028, totalH / segs * 1.12, 0.028);
        pop();
      }
    }
  }
}
""",
    },
]

# -------------------------------------------------------------
# 3. Field Synth Sources (domain: sample)
# -------------------------------------------------------------
SYNTH_ITEMS = [
    {
        "slug": "sarangi-bowed-sympathetic-synth",
        "title": "Sarangi Bowed Sympathetic Synth",
        "description": "North Indian Sarangi bowed gut string synthesizer with stick-slip Helmholtz excitation, microtonal meend glide, sympathetic taraf resonators, and skin-bridge formant.",
        "tags": ["sarangi", "bowed", "sympathetic", "string", "physical", "indian", "synth"],
        "params": {"bow": 0.62, "taraf": 0.58, "glide": 0.45, "body": 0.65},
        "code": """# Sarangi Bowed Sympathetic Synth (Field Synth)
param float bow = 0.62 [0.1, 1.0];
param float taraf = 0.58 [0.0, 1.0];
param float glide = 0.45 [0.0, 1.0];
param float body = 0.65 [0.1, 1.0];

state float p1 = 0; state float p2 = 0;
state float fcur = 220; state float vib = 0;
state float env = 0; state float pg = 0; state float lp = 0;

if (gate > 0.5 && pg <= 0.5) { env = 0.25; }
pg = gate;
if (gate > 0.5) { env = env + (1.0 - env) * 0.0045; } else { env = env * 0.9992; }

# Microtonal meend portamento & slow bow vibrato
fcur = fcur + (freq - fcur) * (0.002 + 0.025 * (1.0 - glide));
vib = (vib + 5.2 / sr) % 1.0;
fvib = fcur * (1.0 + 0.008 * sin(6.2831853 * vib) * env);

p1 = (p1 + fvib / sr) % 1.0;
p2 = (p2 + fvib * 1.501 / sr) % 1.0;

# Helmholtz stick-slip bowed gut waveform + sympathetic fifth resonance
raw = (2.0 * p1 - 1.0) * 0.55 + sin(6.2831853 * p1 + bow * 1.2 * sin(6.2831853 * p1)) * 0.45;
symp = sin(6.2831853 * p2) * 0.35 * taraf;

# Skin-bridge lowpass & warm saturation
lp = lp + clamp(0.18 + 0.35 * body, 0.1, 0.72) * ((raw + symp) - lp);
shaped = lp / (1.0 + abs(lp * 0.45));
out = clamp(shaped * (0.12 + 0.88 * env) * 0.78, -0.92, 0.92);
""",
    },
    {
        "slug": "oberheim-sem-statevar-synth",
        "title": "Oberheim SEM StateVar Synth",
        "description": "Oberheim SEM discrete 12 dB/oct state-variable synthesizer with dual detuned saw/pulse VCOs, continuous LP-Notch-HP filter morph, and soft OTA saturation.",
        "tags": ["oberheim", "sem", "state-variable", "analog", "brass", "filter", "synth"],
        "params": {"cutoff": 0.64, "reso": 0.48, "morph": 0.25, "detune": 0.42},
        "code": """# Oberheim SEM StateVar Synth (Field Synth)
param float cutoff = 0.64 [0.1, 1.0];
param float reso = 0.48 [0.0, 0.9];
param float morph = 0.25 [0.0, 1.0];
param float detune = 0.42 [0.0, 1.0];

state float p1 = 0; state float p2 = 0; state float lfo = 0;
state float env = 0; state float pg = 0; state float lp = 0; state float bp = 0;

if (gate > 0.5 && pg <= 0.5) { env = 1.0; p1 = 0; p2 = 0; }
pg = gate;
if (gate > 0.5) { env = env * 0.99982; } else { env = env * 0.9990; }

lfo = (lfo + 0.45 / sr) % 1.0;
p1 = (p1 + freq / sr) % 1.0;
p2 = (p2 + freq * (1.004 + 0.008 * detune) / sr) % 1.0;

sig = ((2.0 * p1 - 1.0) + sin(6.2831853 * p2 + 0.5 * sin(6.2831853 * lfo))) * 0.40;
fc = clamp(0.08 + 0.48 * cutoff * env, 0.05, 0.58);
hp = sig - lp - (1.1 - 0.7 * reso) * bp;
bp = bp + fc * hp;
lp = lp + fc * bp;

filt = lp * (1.0 - morph) + hp * morph;
sat = filt / (1.0 + abs(filt * 0.45));
out = clamp(sat * (0.10 + 0.90 * env) * 0.80, -0.92, 0.92);
""",
    },
]

# -------------------------------------------------------------
# 4. Field Effects Sources (domain: sample)
# -------------------------------------------------------------
FX_ITEMS = [
    {
        "slug": "quantec-qrs-room-fx",
        "title": "Quantec QRS Room FX",
        "description": "Quantec QRS Yardstick Room Simulator with prime-ratio non-uniform allpass diffusion network, early-reflection cluster, and air-absorption damping.",
        "tags": ["quantec", "qrs", "reverb", "room", "acoustic", "diffusion", "effect"],
        "params": {"mix": 0.48, "decay": 0.65, "damping": 0.60, "width": 0.55},
        "code": """# Quantec QRS Room FX (Field Effect)
param float mix = 0.48 [0.0, 1.0];
param float decay = 0.65 [0.1, 0.9];
param float damping = 0.60 [0.1, 1.0];
param float width = 0.55 [0.0, 1.0];

state float buf = 0; state float lp1 = 0; state float lp2 = 0;
state float a1 = 0; state float a2 = 0; state float a3 = 0; state float a4 = 0;
state float lfo = 0;

lfo = (lfo + 0.28 / sr) % 1.0;
mod = sin(6.2831853 * lfo);

# 4-stage prime-ratio allpass room diffusion with air-absorption damping
x = in + buf * clamp(decay * 0.72, 0.0, 0.80);
g1 = 0.52 + 0.08 * width * mod;
g2 = -0.47;
g3 = 0.58 - 0.06 * width * mod;
g4 = -0.41;

y1 = -g1 * x + a1; a1 = x + g1 * y1;
y2 = -g2 * y1 + a2; a2 = y1 + g2 * y2;
lp1 = lp1 + clamp(0.18 + 0.65 * damping, 0.1, 0.9) * (y2 - lp1);
y3 = -g3 * lp1 + a3; a3 = lp1 + g3 * y3;
y4 = -g4 * y3 + a4; a4 = y3 + g4 * y4;
lp2 = lp2 + clamp(0.15 + 0.60 * damping, 0.1, 0.88) * (y4 - lp2);

buf = lp2 / (1.0 + abs(lp2 * 0.25));
out = clamp((in * (1.0 - mix * 0.45) + buf * mix * 0.90) * 0.52, -0.92, 0.92);
""",
    },
    {
        "slug": "boss-ce1-ensemble-fx",
        "title": "Boss CE-1 Ensemble FX",
        "description": "Boss CE-1 MN3002 BBD analog chorus ensemble with pre-emphasis shelving, dual-rate triangle modulation, and warm JFET preamp saturation.",
        "tags": ["ce1", "chorus", "bbd", "analog", "ensemble", "vintage", "effect"],
        "params": {"mix": 0.55, "rate": 0.42, "depth": 0.64, "warmth": 0.58},
        "code": """# Boss CE-1 Ensemble FX (Field Effect)
param float mix = 0.55 [0.0, 1.0];
param float rate = 0.42 [0.05, 1.0];
param float depth = 0.64 [0.0, 1.0];
param float warmth = 0.58 [0.1, 1.0];

state float lfo1 = 0; state float lfo2 = 0;
state float d1 = 0; state float d2 = 0; state float d3 = 0;
state float pre = 0; state float deemp = 0;

lfo1 = (lfo1 + (0.35 + 2.2 * rate) / sr) % 1.0;
lfo2 = (lfo2 + (0.19 + 0.8 * rate) / sr) % 1.0;
tri1 = 1.0 - 4.0 * abs(lfo1 - 0.5);
tri2 = sin(6.2831853 * lfo2);

# Analog JFET preamp soft saturation + pre-emphasis
drv = in / (1.0 + abs(in * 0.35));
pre = pre + 0.35 * (drv - pre);
emph = drv + 0.25 * (drv - pre);

# Dual-modulated BBD allpass ensemble network
g1 = clamp(0.35 + 0.42 * depth * tri1, -0.82, 0.82);
g2 = clamp(-0.32 + 0.38 * depth * tri2, -0.82, 0.82);
y1 = -g1 * emph + d1; d1 = emph + g1 * y1;
y2 = -g2 * y1 + d2; d2 = y1 + g2 * y2;
y3 = -g1 * y2 + d3; d3 = y2 + g1 * y3;

# De-emphasis warmth
deemp = deemp + clamp(0.22 + 0.55 * warmth, 0.12, 0.85) * (y3 - deemp);
out = clamp(drv * (1.0 - mix * 0.45) + deemp * mix * 0.90, -0.94, 0.94);
""",
    },
]

# -------------------------------------------------------------
# 5. Field Pixel + WebGL Embeds
# -------------------------------------------------------------
PIXEL_ITEMS = [
    {
        "slug": "cholesteric-liquid-crystal",
        "title": "Cholesteric Liquid Crystal",
        "description": "Cholesteric chiral-nematic fingerprint lamellar bands with topological disclination loops, focal-conic amber bursts, and polarized birefringent interference.",
        "embed_desc": "Audio-reactive WebGL cholesteric liquid crystal fingerprint texture.",
        "tags": ["cholesteric", "liquid-crystal", "birefringence", "lamellar", "optics", "pixel"],
        "params": {"pitch": 18.0, "twist": 1.6, "shear": 0.45},
        "code": """# Cholesteric Liquid Crystal (Field Pixel)
param float pitch = 18.0 [8.0, 36.0];
param float twist = 1.6 [0.4, 3.0];
param float shear = 0.45 [0.0, 1.0];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
ph = t * 0.35;

# Topological disclination vortices warping the helical director field
ang1 = atan2(p.y - 0.18, p.x + 0.22);
ang2 = atan2(p.y + 0.21, p.x - 0.19);
warp = vec2(sin(p.y * 5.2 + ph) * 0.18 + cos(ang1) * 0.09 * twist, cos(p.x * 4.8 - ph * 0.8) * 0.18 + sin(ang2) * 0.09 * twist);
q = p + warp * (0.7 + shear * 0.5);

# Chiral-nematic fingerprint lamellar phase
phase = (q.x * 0.85 + q.y * 0.52) * pitch + sin(length(q) * 11.0 - ph * 1.4) * 2.2 * twist + (ang1 - ang2) * 2.0;
band = cos(phase);
ridge = smoothstep(-0.2, 0.85, band);
crest = exp(-abs(band - 0.65) * 6.5);
focal = exp(-abs(sin(phase * 0.5)) * 4.5) * smoothstep(0.35, 0.0, length(p - vec2(0.18, 0.16)));

violet = vec3(0.145, 0.137, 0.180);
olive = vec3(0.365, 0.400, 0.267);
gold = vec3(0.722, 0.663, 0.290);
amber = vec3(0.953, 0.831, 0.471);

rgb = mix(violet, olive, ridge * 0.9);
rgb = mix(rgb, gold, smoothstep(0.25, 0.88, crest));
rgb += amber * (focal * 0.85 + pow(crest, 2.5) * 0.35);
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
  vec2 p = vec2((v_uv.x - 0.5) * aspect, v_uv.y - 0.5);
  float ph = t * 0.35 + audio_mid * 0.5;
  float pitch = 18.0 + audio_bass * 6.0;
  float twist = 1.6 + audio_high * 0.8;

  float ang1 = atan(p.y - 0.18, p.x + 0.22);
  float ang2 = atan(p.y + 0.21, p.x - 0.19);
  vec2 warp = vec2(
    sin(p.y * 5.2 + ph) * 0.18 + cos(ang1) * 0.09 * twist,
    cos(p.x * 4.8 - ph * 0.8) * 0.18 + sin(ang2) * 0.09 * twist
  );
  vec2 q = p + warp * 0.92;

  float phase = (q.x * 0.85 + q.y * 0.52) * pitch + sin(length(q) * 11.0 - ph * 1.4) * 2.2 * twist + (ang1 - ang2) * 2.0;
  float band = cos(phase);
  float ridge = smoothstep(-0.2, 0.85, band);
  float crest = exp(-abs(band - 0.65) * 6.5);
  float focal = exp(-abs(sin(phase * 0.5)) * 4.5) * smoothstep(0.35, 0.0, length(p - vec2(0.18, 0.16)));

  vec3 violet = vec3(0.145, 0.137, 0.180);
  vec3 olive = vec3(0.365, 0.400, 0.267);
  vec3 gold = vec3(0.722, 0.663, 0.290);
  vec3 amber = vec3(0.953, 0.831, 0.471);

  vec3 rgb = mix(violet, olive, ridge * 0.9);
  rgb = mix(rgb, gold, smoothstep(0.25, 0.88, crest));
  rgb += amber * (focal * (0.85 + 0.45 * audio_bass) + pow(crest, 2.5) * (0.35 + 0.35 * audio_high));
  gl_FragColor = vec4(clamp(rgb, 0.0, 1.0), 1.0);
}""",
    },
    {
        "slug": "ising-spin-coarsening",
        "title": "Ising Spin Coarsening",
        "description": "2D Ising ferromagnet spin-domain coarsening field with sharp up-down magnetic domain walls, Curie-point critical opalescence, and slate-ivory contrast.",
        "embed_desc": "Audio-reactive WebGL 2D Ising ferromagnet spin-domain coarsening.",
        "tags": ["ising", "ferromagnet", "phase-transition", "domains", "physics", "pixel"],
        "params": {"scale": 7.5, "quench": 5.5, "drift": 0.40},
        "code": """# Ising Spin Coarsening (Field Pixel)
param float scale = 7.5 [3.0, 14.0];
param float quench = 5.5 [2.0, 10.0];
param float drift = 0.40 [0.0, 1.0];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5) * scale;
ph = t * drift * 0.6;

# Multi-octave spin magnetization field
m1 = sin(p.x * 1.1 + cos(p.y * 0.9 + ph)) * cos(p.y * 1.2 - sin(p.x * 0.8 - ph));
m2 = sin((p.x + p.y) * 2.1 - ph * 1.3) * cos((p.x - p.y) * 2.3 + ph * 0.9) * 0.55;
m3 = sin(p.x * 4.7 + p.y * 3.1 + ph * 2.1) * cos(p.y * 4.3 - p.x * 2.9) * 0.25;

mag = m1 + m2 + m3;
spin_raw = mag * quench * 0.45;
spin = 0.5 + 0.5 * (spin_raw / (1.0 + abs(spin_raw)));
wall = exp(-abs(mag) * (3.5 + quench * 0.6));
crit = 0.5 + 0.5 * sin(p.x * 14.0 + p.y * 11.0 + ph * 4.0);

abyss = vec3(0.059, 0.075, 0.102);
cobalt = vec3(0.180, 0.263, 0.353);
ice = vec3(0.533, 0.663, 0.765);
ivory = vec3(0.949, 0.910, 0.835);

rgb = mix(abyss, cobalt, smoothstep(0.1, 0.65, spin));
rgb = mix(rgb, ice, smoothstep(0.60, 0.96, spin));
rgb += ivory * wall * (0.72 + 0.28 * crit);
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
  float sc = 7.5 + audio_bass * 2.5;
  vec2 p = vec2((v_uv.x - 0.5) * aspect, v_uv.y - 0.5) * sc;
  float ph = t * 0.25 + audio_mid * 0.45;

  float m1 = sin(p.x * 1.1 + cos(p.y * 0.9 + ph)) * cos(p.y * 1.2 - sin(p.x * 0.8 - ph));
  float m2 = sin((p.x + p.y) * 2.1 - ph * 1.3) * cos((p.x - p.y) * 2.3 + ph * 0.9) * 0.55;
  float m3 = sin(p.x * 4.7 + p.y * 3.1 + ph * 2.1) * cos(p.y * 4.3 - p.x * 2.9) * (0.25 + 0.15 * audio_high);

  float mag = m1 + m2 + m3;
  float quench = 5.5 + audio_bass * 2.0;
  float spin = 0.5 + 0.5 * (exp(mag * quench * 0.45) - exp(-mag * quench * 0.45)) / (exp(mag * quench * 0.45) + exp(-mag * quench * 0.45));
  float wall = exp(-abs(mag) * (3.5 + quench * 0.6));
  float crit = 0.5 + 0.5 * sin(p.x * 14.0 + p.y * 11.0 + ph * 4.0);

  vec3 abyss = vec3(0.059, 0.075, 0.102);
  vec3 cobalt = vec3(0.180, 0.263, 0.353);
  vec3 ice = vec3(0.533, 0.663, 0.765);
  vec3 ivory = vec3(0.949, 0.910, 0.835);

  vec3 rgb = mix(abyss, cobalt, smoothstep(0.1, 0.65, spin));
  rgb = mix(rgb, ice, smoothstep(0.60, 0.96, spin));
  rgb += ivory * wall * (0.72 + 0.28 * crit) * (1.0 + 0.35 * audio_high);
  gl_FragColor = vec4(clamp(rgb, 0.0, 1.0), 1.0);
}""",
    },
]


def make_embed_html(it):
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
  id osc
  pos 320 1024
  s code {escaped}
end
node 3 Utility Audio Out
  id audout
  pos 640 1024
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
note osc 0 notes
aud audout 0 osc
aud analyze 0 osc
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

    print("\n=== PACK 72 GATE REPORT ===")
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
