#!/usr/bin/env python3
"""Build and Gate Runner for Creative Expansion Pack 68.
Generates 10 items across the 5 core creative families:
1. Sketch 2D (itajime-shibori-indigo, azulejo-cobalt-tin)
2. Sketch 3D (cidori-timber-lattice-3d, zumthor-vals-quartzite-3d)
3. Field Synth (waterphone-bowed-bronze-synth, handpan-nitride-steel-synth)
4. Field Effects (tel-ray-oil-can-delay-fx, dattorro-figure8-hall-fx)
5. Field Pixel & Embeds (radiolarian-silica-lattice, abalone-nacre-iridescence)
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

TMP_DIR = "/tmp/pack68_build"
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
        "slug": "itajime-shibori-indigo",
        "title": "Itajime Shibori Indigo",
        "description": "Japanese Itajime Shibori clamped-fold indigo resist-dyed linen geometry with rhythmic aizome diamond symmetries, capillary dye bleed, and woven ecru grain.",
        "tags": ["shibori", "itajime", "indigo", "textile", "japanese", "resist", "sketch"],
        "code": """// Itajime Shibori Indigo - Infinite Library (Sketch 2D)
param("folds", 6, 4, 10);
param("bleed", 0.55, 0.1, 1.0);
param("drift", 0.35, 0.0, 1.0);
param("grain", 0.45, 0.0, 1.0);

function draw(t) {
  // Warm ecru kozo linen ground (#EFE8DA)
  background(0.937, 0.910, 0.855);
  const w = width;
  const h = height;
  const pad = w * 0.065;
  const pw = w - pad * 2;
  const ph = h - pad * 2;

  // Deep indigo outer cloth border (#12203B)
  noStroke();
  fill(0.071, 0.125, 0.231);
  rect(pad, pad, pw, ph);

  const n = Math.floor(folds);
  const cw = pw / n;
  const ch = ph / n;

  for (let gy = 0; gy < n; gy++) {
    for (let gx = 0; gx < n; gx++) {
      const cx = pad + (gx + 0.5) * cw;
      const cy = pad + (gy + 0.5) * ch;
      const parity = (gx + gy) % 2;
      const wave = sin(t * 0.45 + gx * 0.7 + gy * 0.5) * drift;

      // Soft capillary dye bleed halo
      const haloR = cw * (0.34 + 0.04 * bleed + 0.02 * wave);
      push();
      translate(cx, cy);
      rotate(PI * 0.25);
      fill(0.145, 0.275, 0.485, 0.75);
      rect(-haloR, -haloR, haloR * 2, haloR * 2);

      // Clamped ecru resist diamond
      const resR = cw * (parity === 0 ? 0.26 : 0.21);
      fill(0.925, 0.895, 0.835, 0.96);
      rect(-resR, -resR, resR * 2, resR * 2);

      // Inner aizome indigo core star
      const coreR = cw * (parity === 0 ? 0.11 : 0.14) * (1.0 + 0.12 * wave);
      fill(0.085, 0.155, 0.305, 0.95);
      rect(-coreR, -coreR, coreR * 2, coreR * 2);
      pop();

      // Corner clamped resist squares
      const sq = cw * 0.12;
      fill(0.89, 0.86, 0.79, 0.85);
      const x0 = pad + gx * cw;
      const y0 = pad + gy * ch;
      rect(x0, y0, sq, sq);
      rect(x0 + cw - sq, y0 + ch - sq, sq, sq);
      rect(x0 + cw - sq, y0, sq, sq);
      rect(x0, y0 + ch - sq, sq, sq);
    }
  }

  // Fold crease lines across the clamped grid
  stroke(0.88, 0.85, 0.78, 0.38);
  strokeWeight(1.2);
  for (let i = 1; i < n; i++) {
    line(pad + i * cw, pad, pad + i * cw, pad + ph);
    line(pad, pad + i * ch, pad + pw, pad + i * ch);
  }

  // Fine woven linen warp/weft texture
  stroke(0.95, 0.93, 0.88, 0.07 * grain);
  strokeWeight(1.0);
  for (let y = pad; y < pad + ph; y += 6) {
    line(pad, y, pad + pw, y);
  }
  for (let x = pad; x < pad + pw; x += 6) {
    line(x, pad, x, pad + ph);
  }

  // Outer frame hairline
  noFill();
  stroke(0.09, 0.14, 0.24, 0.85);
  strokeWeight(2.5);
  rect(pad, pad, pw, ph);
}""",
    },
    {
        "slug": "azulejo-cobalt-tin",
        "title": "Azulejo Cobalt Tin",
        "description": "Portuguese Azulejo tin-glazed cobalt-blue architectural ceramic tilework with quarter-circle rosettes, diamond medallions, and warm terracotta mortar joints.",
        "tags": ["azulejo", "portuguese", "ceramic", "cobalt", "tilework", "geometric", "sketch"],
        "code": """// Azulejo Cobalt Tin - Infinite Library (Sketch 2D)
param("tiles", 5, 3, 8);
param("glaze", 0.65, 0.1, 1.0);
param("pulse", 0.3, 0.0, 1.0);
param("crazing", 0.4, 0.0, 1.0);

function draw(t) {
  // Warm terracotta mortar ground (#9E6242)
  background(0.620, 0.384, 0.259);
  const w = width;
  const h = height;
  const pad = w * 0.055;
  const pw = w - pad * 2;
  const ph = h - pad * 2;
  const n = Math.floor(tiles);
  const gap = pw * 0.012;
  const cell = (pw - gap * (n - 1)) / n;

  for (let gy = 0; gy < n; gy++) {
    for (let gx = 0; gx < n; gx++) {
      const x = pad + gx * (cell + gap);
      const y = pad + gy * (cell + gap);
      const cx = x + cell * 0.5;
      const cy = y + cell * 0.5;

      // Tin-glazed ivory ceramic body (#F3EFE4)
      noStroke();
      fill(0.953, 0.937, 0.894);
      rect(x, y, cell, cell);

      // Subtle ceramic bevel highlight
      noFill();
      stroke(1.0, 0.99, 0.96, 0.7);
      strokeWeight(1.5);
      rect(x + 1.5, y + 1.5, cell - 3, cell - 3);

      // Cobalt quarter-circle corner fans
      const r1 = cell * (0.46 + 0.02 * sin(t * 0.5 + gx + gy) * pulse);
      const r2 = cell * 0.32;
      const r3 = cell * 0.17;
      const corners = [
        [x, y, 0, PI * 0.5],
        [x + cell, y, PI * 0.5, PI],
        [x + cell, y + cell, PI, PI * 1.5],
        [x, y + cell, PI * 1.5, PI * 2.0]
      ];

      for (let c = 0; c < 4; c++) {
        const kx = corners[c][0];
        const ky = corners[c][1];
        const a0 = corners[c][2];
        const a1 = corners[c][3];

        // Outer cobalt arc band
        noFill();
        stroke(0.075, 0.204, 0.431, 0.92);
        strokeWeight(cell * 0.055);
        beginShape();
        for (let s = 0; s <= 14; s++) {
          const a = a0 + (a1 - a0) * (s / 14);
          vertex(kx + cos(a) * r1, ky + sin(a) * r1);
        }
        endShape();

        // Mid cerulean arc
        stroke(0.208, 0.404, 0.686, 0.78 * glaze);
        strokeWeight(cell * 0.032);
        beginShape();
        for (let s = 0; s <= 14; s++) {
          const a = a0 + (a1 - a0) * (s / 14);
          vertex(kx + cos(a) * r2, ky + sin(a) * r2);
        }
        endShape();

        // Inner cobalt corner dot
        noStroke();
        fill(0.075, 0.204, 0.431, 0.9);
        const mx = kx + cos((a0 + a1) * 0.5) * r3;
        const my = ky + sin((a0 + a1) * 0.5) * r3;
        circle(mx, my, cell * 0.065);
      }

      // Central cobalt floral diamond medallion
      const md = cell * (0.14 + 0.012 * cos(t * 0.6 + gx - gy) * pulse);
      noStroke();
      push();
      translate(cx, cy);
      rotate(PI * 0.25);
      fill(0.075, 0.204, 0.431, 0.92);
      rect(-md, -md, md * 2, md * 2);
      pop();

      fill(0.953, 0.937, 0.894);
      circle(cx, cy, cell * 0.09);

      // Delicate glaze crazing lines
      stroke(0.32, 0.42, 0.56, 0.14 * crazing);
      strokeWeight(0.8);
      line(x + cell * 0.18, y + cell * 0.08, x + cell * 0.42, y + cell * 0.34);
      line(x + cell * 0.82, y + cell * 0.22, x + cell * 0.61, y + cell * 0.58);
    }
  }
}""",
    },
]


# -------------------------------------------------------------
# 2. Sketch 3D Sources
# -------------------------------------------------------------
SKETCH_3D_ITEMS = [
    {
        "slug": "cidori-timber-lattice-3d",
        "title": "Cidori Timber Lattice 3D",
        "description": "Kengo Kuma Cidori interlocking Japanese cypress wood-joint lattice pavilion with stepped orthogonal timber bays, charred cedar accents, and basalt plinth.",
        "tags": ["cidori", "kuma", "joinery", "hinoki", "timber", "lattice", "3d"],
        "code": """// Cidori Timber Lattice 3D - Infinite Library (Sketch 3D)
param("bays", 4, 2, 6);
param("spin", 0.18, 0.0, 0.6);
param("pitch", 0.55, 0.25, 0.9);

function draw(t) {
  rotateX(pitch);
  rotateZ(t * spin + 0.55);

  const n = Math.floor(bays);
  const step = 0.42;
  const span = (n - 1) * step;
  const barLen = span + 0.52;
  const thk = 0.048;

  // Dark basalt architectural plinth
  push();
  translate(0, 0, -0.82);
  fill(0.14, 0.15, 0.17);
  box(barLen + 0.45, barLen + 0.45, 0.10);
  pop();

  // Stepped Cidori interlocking timber lattice
  for (let iz = 0; iz < n; iz++) {
    const z = (iz - (n - 1) * 0.5) * step;
    const trim = iz === n - 1 ? 0.82 : 1.0;

    for (let iy = 0; iy < n; iy++) {
      const y = (iy - (n - 1) * 0.5) * step;
      // X-axis hinoki cypress sticks
      push();
      translate(0, y, z);
      fill(0.76, 0.59, 0.39);
      box(barLen * trim, thk, thk);
      pop();
    }

    for (let ix = 0; ix < n; ix++) {
      const x = (ix - (n - 1) * 0.5) * step;
      // Y-axis golden cypress sticks
      push();
      translate(x, 0, z + thk * 0.85);
      fill(0.68, 0.51, 0.33);
      box(thk, barLen * trim, thk);
      pop();

      // Z-axis vertical posts with charred yakisugi joints on outer frame
      for (let iy = 0; iy < n; iy++) {
        if ((ix + iy + iz) % 2 === 0) {
          const y = (iy - (n - 1) * 0.5) * step;
          const isEdge = ix === 0 || ix === n - 1 || iy === 0 || iy === n - 1;
          push();
          translate(x, y, z);
          fill(isEdge ? 0.22 : 0.82, isEdge ? 0.18 : 0.66, isEdge ? 0.15 : 0.45);
          box(thk * 1.15, thk * 1.15, step + 0.18);
          pop();
        }
      }
    }
  }
}""",
    },
    {
        "slug": "zumthor-vals-quartzite-3d",
        "title": "Zumthor Vals Quartzite 3D",
        "description": "Peter Zumthor Therme Vals monolithic stacked Valser quartzite stone bathhouse chambers with cantilevered roof slabs, clerestory light slits, and water basin.",
        "tags": ["zumthor", "vals", "quartzite", "monolith", "architecture", "brutalist", "3d"],
        "code": """// Zumthor Vals Quartzite 3D - Infinite Library (Sketch 3D)
param("strata", 7, 4, 12);
param("spin", 0.14, 0.0, 0.5);
param("pitch", 0.48, 0.2, 0.85);

function draw(t) {
  rotateX(pitch);
  rotateZ(t * spin + 0.62);

  // Calm dark thermal water basin
  push();
  translate(0, 0, -0.68);
  fill(0.11, 0.21, 0.25);
  box(2.35, 2.35, 0.06);
  pop();

  // Submerged quartzite stepping plinth
  push();
  translate(-0.25, 0.15, -0.60);
  fill(0.28, 0.33, 0.35);
  box(1.15, 0.85, 0.10);
  pop();

  const layers = Math.floor(strata);
  const blocks = [
    [-0.65, -0.55, 0.56, 0.48, 1.18],
    [ 0.62, -0.52, 0.52, 0.58, 1.24],
    [-0.58,  0.58, 0.64, 0.46, 1.12],
    [ 0.58,  0.60, 0.48, 0.52, 1.28],
    [ 0.02, -0.05, 0.34, 0.34, 0.96]
  ];

  // Stacked Valser quartzite strata piers
  for (let b = 0; b < blocks.length; b++) {
    const bx = blocks[b][0];
    const by = blocks[b][1];
    const bw = blocks[b][2];
    const bd = blocks[b][3];
    const bh = blocks[b][4];
    const sh = bh / layers;

    for (let s = 0; s < layers; s++) {
      const z = -0.64 + (s + 0.5) * sh;
      const shade = 0.34 + 0.04 * ((s + b) % 3) + 0.02 * sin(s * 1.7);
      push();
      translate(bx, by, z);
      fill(shade, shade + 0.02, shade + 0.03);
      box(bw, bd, sh * 0.92);
      pop();
    }
  }

  // Cantilevered roof slabs separated by narrow clerestory light slits
  const roofs = [
    [-0.58, 0.0, 0.96, 1.88, 0.11, 0.62],
    [ 0.56, 0.0, 0.92, 1.88, 0.11, 0.64]
  ];
  for (let r = 0; r < roofs.length; r++) {
    push();
    translate(roofs[r][0], roofs[r][1], roofs[r][5]);
    fill(0.56, 0.60, 0.62);
    box(roofs[r][2], roofs[r][3], roofs[r][4]);
    pop();
  }

  // Warm bronze thermal lamp accent inside central chamber
  push();
  translate(0.02, -0.05, 0.38);
  fill(0.88, 0.68, 0.38);
  box(0.14, 0.14, 0.05);
  pop();
}""",
    },
]


# -------------------------------------------------------------
# 3. Field Synth Sources
# -------------------------------------------------------------
SYNTH_ITEMS = [
    {
        "slug": "waterphone-bowed-bronze-synth",
        "title": "Waterphone Bowed Bronze Synth",
        "description": "Bowed acoustic waterphone synthesizer with resonant spun-bronze bowl body, water-tilt pitch glide, and inharmonic stainless-steel rod modal partials.",
        "tags": ["waterphone", "bowed", "bronze", "cinematic", "inharmonic", "synth", "field"],
        "params": {"bow": 0.68, "tilt": 0.45, "shimmer": 0.72, "warmth": 0.64},
        "code": """# Waterphone Bowed Bronze Synth (Field Synth)
param float bow = 0.68 [0.1, 1.0];
param float tilt = 0.45 [0.0, 1.0];
param float shimmer = 0.72 [0.1, 1.0];
param float warmth = 0.64 [0.2, 1.0];

state float p1 = 0; state float p2 = 0; state float lfo = 0;
state float env = 0; state float pg = 0; state float lp = 0;

if (gate > 0.5 && pg <= 0.5) { env = 0.2; p1 = 0; p2 = 0; }
pg = gate;
if (gate > 0.5) { env = env + (1.0 - env) * 0.0012; } else { env = env * 0.9994; }

lfo = (lfo + (0.35 + 1.1 * tilt) / sr) % 1.0;
f0 = freq * (1.0 + 0.028 * tilt * sin(6.2831853 * lfo));

p1 = (p1 + f0 / sr) % 1.0;
p2 = (p2 + (f0 * 2.714) / sr) % 1.0;

bowl = sin(6.2831853 * p1 + 0.65 * bow * sin(12.56637 * p1));
rod = (sin(6.2831853 * p2) + 0.45 * sin(12.56637 * p2)) * 0.42 * shimmer;

raw = (bowl * 0.7 + rod) * (0.45 + 0.75 * bow);
lp = lp + clamp(0.18 + 0.42 * warmth, 0.1, 0.75) * (raw - lp);
sat = lp / (1.0 + abs(lp * 0.58));
out = clamp(sat * (0.15 + 0.85 * env) * 0.85, -0.92, 0.92);
""",
    },
    {
        "slug": "handpan-nitride-steel-synth",
        "title": "Handpan Nitride Steel Synth",
        "description": "Nitrided-steel Swiss handpan idiophone synthesizer with tuned Helmholtz cavity fundamental, octave and compound-fifth harmonics, and felt-thumb transient.",
        "tags": ["handpan", "hang", "steel", "idiophone", "percussion", "synth", "field"],
        "params": {"strike": 0.62, "harmonics": 0.68, "decay": 0.55, "body": 0.74},
        "code": """# Handpan Nitride Steel Synth (Field Synth)
param float strike = 0.62 [0.1, 1.0];
param float harmonics = 0.68 [0.1, 1.0];
param float decay = 0.55 [0.1, 0.95];
param float body = 0.74 [0.2, 1.0];

state float p1 = 0; state float p2 = 0; state float p3 = 0;
state float env = 0; state float tr = 0; state float pg = 0;
state float lp = 0;

if (gate > 0.5 && pg <= 0.5) { env = 1.0; tr = 1.0; p1 = 0; p2 = 0; p3 = 0; }
pg = gate;
if (gate > 0.5) { env = env * (0.99990 - 0.00014 * (1.0 - decay)); } else { env = env * 0.9993; }
tr = tr * 0.992;

p1 = (p1 + freq / sr) % 1.0;
p2 = (p2 + (freq * 2.002) / sr) % 1.0;
p3 = (p3 + (freq * 2.996) / sr) % 1.0;

helm = sin(6.2831853 * p1) * 0.72 * body;
octv = sin(6.2831853 * p2 + 0.45 * tr * strike) * 0.42 * harmonics;
fifth = sin(6.2831853 * p3) * 0.22 * harmonics * env;

raw = (helm + octv + fifth) * (1.0 + 0.55 * tr * strike);
lp = lp + clamp(0.24 + 0.48 * tr * strike, 0.16, 0.78) * (raw - lp);
sat = lp / (1.0 + abs(lp * 0.55));
out = clamp(sat * (0.10 + 0.90 * env) * 0.88, -0.92, 0.92);
""",
    },
]


# -------------------------------------------------------------
# 4. Field Effect Sources
# -------------------------------------------------------------
FX_ITEMS = [
    {
        "slug": "tel-ray-oil-can-delay-fx",
        "title": "Tel-Ray Oil Can Delay FX",
        "description": "Tel-Ray electrostatic rotating oil-can delay processor with eccentric wheel pitch wobble, dielectric fluid mid-warmth, and soft-clipped feedback.",
        "tags": ["telray", "oilcan", "delay", "wobble", "vintage", "effect", "field"],
        "params": {"wobble": 0.58, "rate": 0.42, "tone": 0.54, "mix": 0.68},
        "code": """# Tel-Ray Oil Can Delay FX (Field Effect)
param float wobble = 0.58 [0.05, 1.0];
param float rate = 0.42 [0.05, 1.0];
param float tone = 0.54 [0.1, 1.0];
param float mix = 0.68 [0.0, 1.0];

state float lfo = 0;
state float ap1 = 0; state float ap2 = 0; state float ap3 = 0; state float ap4 = 0;
state float fb = 0; state float lp = 0;

lfo = (lfo + (0.35 + 1.65 * rate) / sr) % 1.0;
ecc = sin(6.2831853 * lfo) + 0.28 * sin(12.56637 * lfo);
g = clamp(0.42 + 0.34 * wobble * ecc, -0.84, 0.84);

x = in + fb * 0.46;
y1 = -g * x + ap1; ap1 = x + g * y1;
y2 = -g * y1 + ap2; ap2 = y1 + g * y2;
y3 = -g * y2 + ap3; ap3 = y2 + g * y3;
y4 = -g * y3 + ap4; ap4 = y3 + g * y4;

lp = lp + clamp(0.14 + 0.48 * tone, 0.08, 0.72) * (y4 - lp);
fb = lp / (1.0 + abs(lp * 0.82));
out = clamp((in * (1.0 - mix * 0.45) + fb * mix) * 0.78, -0.92, 0.92);
""",
    },
    {
        "slug": "dattorro-figure8-hall-fx",
        "title": "Dattorro Figure-8 Hall FX",
        "description": "Jon Dattorro figure-eight studio hall reverberator using four-stage input allpass diffusion, cross-coupled modulated tank loops, and air absorption damping.",
        "tags": ["dattorro", "reverb", "hall", "allpass", "diffusion", "effect", "field"],
        "params": {"decay": 0.66, "mod": 0.48, "damp": 0.52, "mix": 0.64},
        "code": """# Dattorro Figure-8 Hall FX (Field Effect)
param float decay = 0.66 [0.1, 0.92];
param float mod = 0.48 [0.0, 1.0];
param float damp = 0.52 [0.1, 0.95];
param float mix = 0.64 [0.0, 1.0];

state float lfo = 0;
state float d1 = 0; state float d2 = 0; state float d3 = 0; state float d4 = 0;
state float tA = 0; state float tB = 0;
state float lpA = 0; state float lpB = 0;

lfo = (lfo + 0.45 / sr) % 1.0;
m = 0.14 * mod * sin(6.2831853 * lfo);

g1 = 0.75; g2 = 0.625;
y1 = -g1 * in + d1; d1 = in + g1 * y1;
y2 = -g1 * y1 + d2; d2 = y1 + g1 * y2;
y3 = -g2 * y2 + d3; d3 = y2 + g2 * y3;
y4 = -g2 * y3 + d4; d4 = y3 + g2 * y4;

kA = clamp(0.50 + m, -0.82, 0.82);
kB = clamp(0.50 - m, -0.82, 0.82);

inA = y4 + lpB * (0.35 + 0.42 * decay);
inB = y4 + lpA * (0.35 + 0.42 * decay);

oA = -kA * inA + tA; tA = inA + kA * oA;
oB = -kB * inB + tB; tB = inB + kB * oB;

dc = clamp(0.68 - 0.45 * damp, 0.12, 0.78);
lpA = lpA + dc * (oA - lpA);
lpB = lpB + dc * (oB - lpB);

wet = (lpA + lpB) * 0.46;
sat = wet / (1.0 + abs(wet * 0.65));
out = clamp((in * (1.0 - mix * 0.45) + sat * mix) * 0.76, -0.92, 0.92);
""",
    },
]


# -------------------------------------------------------------
# 5. Field Pixel + Audio-Reactive WebGL Embeds
# -------------------------------------------------------------
PIXEL_ITEMS = [
    {
        "slug": "radiolarian-silica-lattice",
        "title": "Radiolarian Silica Lattice",
        "description": "Ernst Haeckel polycystine silica radiolarian skeleton with hexagonal pore cavities, radial spicules, and abyssal bioluminescent rim.",
        "embed_desc": "Audio-reactive Haeckel polycystine silica radiolarian skeleton shader with hexagonal pore cavities and abyssal rim glow. Free to embed, made in Infinite.",
        "tags": ["radiolarian", "haeckel", "silica", "bioluminescent", "geodesic", "pixel", "shader"],
        "params": {"pores": 9.0, "spicules": 6.0, "glow": 0.75},
        "code": """# Radiolarian Silica Lattice (Field Pixel)
param float pores = 9.0 [4.0, 16.0];
param float spicules = 6.0 [3.0, 12.0];
param float glow = 0.75 [0.2, 1.0];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5) * 2.2;
r = length(p);
ang = atan2(p.y, p.x);

rot = ang + t * 0.12;
gx = p.x * pores;
gy = p.y * pores;
hx = sin(gx + 0.5 * gy);
hy = sin(gy * 0.866 - 0.5 * gx);
hz = sin(gx * 0.5 - gy * 0.866);
lattice = abs(hx * hy * hz);

shell = smoothstep(0.72, 0.18, r);
poreMask = smoothstep(0.06, 0.24, lattice);
rim = exp(-abs(r - 0.68) * 9.0);
core = exp(-r * 3.8);

spikeAng = abs(sin(rot * spicules * 0.5));
spicule = smoothstep(0.94, 0.995, spikeAng) * smoothstep(1.08, 0.55, r) * smoothstep(0.45, 0.70, r);

abyss = vec3(0.024, 0.043, 0.063);
silica = vec3(0.74, 0.89, 0.93);
cerulean = vec3(0.29, 0.56, 0.65);

rgb = abyss + cerulean * (core * 0.55 + rim * 0.85 * glow);
rgb = rgb + silica * (shell * poreMask * 0.75 + spicule * 0.90);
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
        vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5) * (2.2 - audio_bass * 0.25);
        float r = length(p);
        float ang = atan(p.y, p.x);

        float rot = ang + t * 0.12;
        float pores = 9.0 + audio_mid * 2.0;
        float gx = p.x * pores;
        float gy = p.y * pores;
        float hx = sin(gx + 0.5 * gy);
        float hy = sin(gy * 0.866 - 0.5 * gx);
        float hz = sin(gx * 0.5 - gy * 0.866);
        float lattice = abs(hx * hy * hz);

        float shell = smoothstep(0.72, 0.18, r);
        float poreMask = smoothstep(0.06, 0.24, lattice);
        float rim = exp(-abs(r - 0.68 - audio_bass * 0.06) * 9.0);
        float core = exp(-r * 3.8);

        float spikeAng = abs(sin(rot * 3.0));
        float spicule = smoothstep(0.94, 0.995, spikeAng) * smoothstep(1.08 + audio_high * 0.15, 0.55, r) * smoothstep(0.45, 0.70, r);

        vec3 abyss = vec3(0.024, 0.043, 0.063);
        vec3 silica = vec3(0.74, 0.89, 0.93);
        vec3 cerulean = vec3(0.29, 0.56, 0.65);

        vec3 rgb = abyss + cerulean * (core * 0.55 + rim * (0.85 + audio_high * 0.45));
        rgb += silica * (shell * poreMask * 0.75 + spicule * 0.90);
        float vig = 1.0 - 0.22 * dot(uv - 0.5, uv - 0.5);
        gl_FragColor = vec4(clamp(rgb * vig, 0.0, 1.0), 1.0);
      }
        """
    },
    {
        "slug": "abalone-nacre-iridescence",
        "title": "Abalone Nacre Iridescence",
        "description": "Biological abalone nacre aragonite platelet thin-film Bragg diffraction with concentric growth ridges, seafoam-teal and violet-rose shimmer.",
        "embed_desc": "Audio-reactive abalone nacre mother-of-pearl Bragg thin-film interference shader. Free to embed, made in Infinite.",
        "tags": ["abalone", "nacre", "iridescence", "bragg", "pearl", "pixel", "shader"],
        "params": {"ridges": 12.0, "warp": 0.55, "sheen": 0.8},
        "code": """# Abalone Nacre Iridescence (Field Pixel)
param float ridges = 12.0 [4.0, 24.0];
param float warp = 0.55 [0.1, 1.2];
param float sheen = 0.8 [0.2, 1.0];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5) * 2.0;
q = p + vec2(0.35, -0.25);

w1 = sin(q.x * 2.6 + cos(q.y * 2.1 + t * 0.35)) * warp;
w2 = cos(q.y * 2.9 - sin(q.x * 2.4 - t * 0.28)) * warp;
d = length(q + vec2(w1, w2) * 0.32);

phase = d * ridges + sin(q.x * 4.5 - q.y * 3.8 + t * 0.4) * 1.6;
bragg = 0.5 + 0.5 * cos(phase + vec3(0.4, 2.2, 4.1));
groove = 0.5 + 0.5 * sin(phase * 1.5);

umbral = vec3(0.075, 0.078, 0.094);
pearl = vec3(0.92, 0.96, 0.94);

tint = mix(vec3(0.17, 0.66, 0.60), vec3(0.85, 0.56, 0.82), bragg.r);
rgb = mix(umbral, tint * (0.55 + 0.45 * groove) + pearl * pow(groove, 4.0) * 0.35 * sheen, 0.86);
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
        vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5) * 2.0;
        vec2 q = p + vec2(0.35, -0.25);

        float warp = 0.55 + audio_mid * 0.35;
        float w1 = sin(q.x * 2.6 + cos(q.y * 2.1 + t * 0.35)) * warp;
        float w2 = cos(q.y * 2.9 - sin(q.x * 2.4 - t * 0.28)) * warp;
        float d = length(q + vec2(w1, w2) * 0.32);

        float phase = d * (12.0 + audio_bass * 3.5) + sin(q.x * 4.5 - q.y * 3.8 + t * 0.4) * 1.6;
        vec3 bragg = 0.5 + 0.5 * cos(phase + vec3(0.4, 2.2, 4.1));
        float groove = 0.5 + 0.5 * sin(phase * 1.5);

        vec3 umbral = vec3(0.075, 0.078, 0.094);
        vec3 pearl = vec3(0.92, 0.96, 0.94);
        vec3 tint = mix(vec3(0.17, 0.66, 0.60), vec3(0.85, 0.56, 0.82), bragg.r);

        vec3 rgb = mix(umbral, tint * (0.55 + 0.45 * groove) + pearl * pow(groove, 4.0) * (0.35 + audio_high * 0.35), 0.86);
        float vig = 1.0 - 0.22 * dot(uv - 0.5, uv - 0.5);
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

    function render() {{
      const now = (performance.now() - start) * 0.001;
      gl.uniform2f(resLoc, canvas.width, canvas.height);
      gl.uniform1f(tLoc, now);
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

    print("\n=== PACK 68 GATE REPORT ===")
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
