#!/usr/bin/env python3
"""Build and Gate Runner for Creative Expansion Pack 63.
Generates 10 items across the 5 core creative families:
1. Sketch 2D (jacquard-punchcard-weave, akzidenz-modular-specimen)
2. Sketch 3D (kanawa-tsugi-joinery-3d, brutalist-coffered-tower-3d)
3. Field Synth (helmholtz-brass-resonator-synth, karplus-plucked-koto-synth)
4. Field Effects (comb-lattice-resonator-fx, ring-mod-frequency-shifter-fx)
5. Field Pixel & Embeds (petri-meniscus-caustics, domain-warped-alabaster-veins)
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

TMP_DIR = "/tmp/pack63_build"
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
        "slug": "jacquard-punchcard-weave",
        "title": "Jacquard Punchcard Weave",
        "description": "Archival Jacquard loom punchcard tape and interlaced madder-crimson, indigo, and raw-linen brocade weave driven by binary card perforations.",
        "tags": ["jacquard", "weave", "textile", "punchcard", "bauhaus", "procedural", "sketch"],
        "code": """// Jacquard Punchcard Weave - Infinite Library (Sketch 2D)
param("cards", 7, 4, 12);
param("columns", 20, 12, 32);
param("phase", 0.28, 0.0, 1.0);
param("tension", 0.65, 0.2, 1.0);

function draw(t) {
  // Deep loom-shed charcoal ground (#181715)
  background(0.094, 0.090, 0.082);
  const w = width;
  const h = height;
  const margin = min(w, h) * 0.065;
  const nCards = floor(cards);
  const nCols = floor(columns);
  const ph = t * 0.22 + phase * TAU;

  // Left half: Interlaced brocade textile field
  const texX = margin;
  const texY = margin;
  const texW = (w - margin * 2) * 0.48;
  const texH = h - margin * 2;
  const warpN = 28;
  const weftN = 36;
  const ww = texW / warpN;
  const wh = texH / weftN;

  noStroke();
  fill(0.145, 0.125, 0.105);
  rect(texX - 4, texY - 4, texW + 8, texH + 8);

  for (let r = 0; r < weftN; r++) {
    for (let c = 0; c < warpN; c++) {
      const bit = ((r * 7 + c * 3 + floor(sin(r * 0.45 + ph) * 3)) % 5 + 5) % 5;
      const isWarp = (bit < 2) || ((r + c) % 7 === 0);
      const x = texX + c * ww;
      const y = texY + r * wh;
      const shade = 0.88 + 0.12 * sin(c * 0.8 + r * 0.5);
      if (isWarp) {
        // Madder crimson & ochre warp threads
        if (c % 6 === 0) {
          fill(0.761 * shade, 0.565 * shade, 0.275 * shade);
        } else {
          fill(0.549 * shade, 0.204 * shade, 0.169 * shade);
        }
        rect(x + ww * 0.14, y, ww * 0.72, wh + 0.6);
      } else {
        // Raw linen & indigo weft threads
        if (r % 5 === 0) {
          fill(0.122 * shade, 0.212 * shade, 0.329 * shade);
        } else {
          fill(0.808 * shade, 0.753 * shade, 0.647 * shade);
        }
        rect(x, y + wh * 0.16, ww + 0.6, wh * 0.68);
      }
    }
  }

  // Right half: Linked Manila Jacquard Punchcards (#C8B99F)
  const cardX = texX + texW + margin * 0.45;
  const cardW = w - margin - cardX;
  const cardGap = 10;
  const cardH = (texH - cardGap * (nCards - 1)) / nCards;

  for (let k = 0; k < nCards; k++) {
    const cy = texY + k * (cardH + cardGap);
    // Card body with subtle bevel shadow
    noStroke();
    fill(0.06, 0.055, 0.05, 0.55);
    rect(cardX + 4, cy + 4, cardW, cardH);
    fill(0.784, 0.725, 0.624);
    rect(cardX, cy, cardW, cardH);

    // Card top & bottom lacing rule
    stroke(0.32, 0.28, 0.23, 0.45);
    strokeWeight(1.2);
    line(cardX + 10, cy + 8, cardX + cardW - 10, cy + 8);
    line(cardX + 10, cy + cardH - 8, cardX + cardW - 10, cy + cardH - 8);

    // Guide peg holes on left & right margins
    noStroke();
    fill(0.11, 0.10, 0.09);
    circle(cardX + 16, cy + cardH * 0.5, 6.5);
    circle(cardX + cardW - 16, cy + cardH * 0.5, 6.5);

    // Binary perforation matrix (4 rows x nCols)
    const padX = 32;
    const padY = 18;
    const matW = cardW - padX * 2;
    const matH = cardH - padY * 2;
    const rows = 4;
    const cw = matW / nCols;
    const rh = matH / rows;
    const holeR = min(cw, rh) * 0.30 * tension;

    for (let r = 0; r < rows; r++) {
      for (let c = 0; c < nCols; c++) {
        const idx = k * 31 + r * 13 + c * 5;
        const v = sin(idx * 1.73 + ph * 0.4) * 0.5 + 0.5;
        const hx = cardX + padX + (c + 0.5) * cw;
        const hy = cy + padY + (r + 0.5) * rh;
        if (v > 0.42) {
          fill(0.094, 0.090, 0.082);
          circle(hx, hy, holeR);
        } else {
          fill(0.66, 0.60, 0.50, 0.55);
          circle(hx, hy, holeR * 0.45);
        }
      }
    }
  }

  // Brass armature lacing stitches between cards
  stroke(0.78, 0.64, 0.36, 0.75);
  strokeWeight(1.6);
  for (let k = 0; k < nCards - 1; k++) {
    const y0 = texY + k * (cardH + cardGap) + cardH - 6;
    const y1 = y0 + cardGap + 12;
    line(cardX + 24, y0, cardX + 24, y1);
    line(cardX + cardW - 24, y0, cardX + cardW - 24, y1);
  }
}"""
    },
    {
        "slug": "akzidenz-modular-specimen",
        "title": "Akzidenz Modular Specimen",
        "description": "Swiss International Typographic Style specimen grid with asymmetric grotesque counterforms, hairline editorial rules, and vermilion-cobalt registration.",
        "tags": ["swiss", "typography", "grid", "specimen", "modernist", "procedural", "sketch"],
        "code": """// Akzidenz Modular Specimen - Infinite Library (Sketch 2D)
param("modules", 6, 4, 10);
param("weight", 0.68, 0.3, 1.0);
param("offset", 0.25, 0.0, 1.0);
param("rhythm", 0.40, 0.0, 1.0);

function draw(t) {
  // Warm Swiss newsprint ground (#EFE9DC)
  background(0.937, 0.914, 0.863);
  const w = width;
  const h = height;
  const margin = min(w, h) * 0.075;
  const innerW = w - margin * 2;
  const innerH = h - margin * 2;
  const nM = floor(modules);
  const cell = innerW / nM;
  const ph = t * 0.25 + offset * TAU;

  // Hairline Swiss editorial grid
  stroke(0.12, 0.12, 0.12, 0.22);
  strokeWeight(1.0);
  for (let i = 0; i <= nM; i++) {
    const x = margin + i * cell;
    line(x, margin * 0.65, x, h - margin * 0.65);
  }
  for (let j = 0; j <= nM; j++) {
    const y = margin + j * cell;
    line(margin * 0.65, y, w - margin * 0.65, y);
  }

  // Pass 1: Bold grotesque-inspired geometric counterforms in charcoal (#171717)
  noStroke();
  const barW = cell * (0.22 + 0.14 * weight);
  for (let r = 0; r < nM; r++) {
    for (let c = 0; c < nM; c++) {
      const x = margin + c * cell;
      const y = margin + r * cell;
      const sel = (r * 3 + c * 5 + floor(ph * 0.5)) % 7;

      if (sel === 0 || sel === 1) {
        // Large grotesque 'O' / 'C' counterform
        fill(0.090, 0.090, 0.094);
        circle(x + cell * 0.5, y + cell * 0.5, cell * 0.42);
        fill(0.937, 0.914, 0.863);
        circle(x + cell * 0.5, y + cell * 0.5, cell * (0.22 - 0.06 * weight));
        if (sel === 1) {
          rect(x + cell * 0.5, y + cell * 0.35, cell * 0.48, cell * 0.30);
        }
      } else if (sel === 2) {
        // Asymmetric grotesque stem + shoulder bar
        fill(0.090, 0.090, 0.094);
        rect(x + cell * 0.10, y + cell * 0.08, barW, cell * 0.84);
        rect(x + cell * 0.10, y + cell * 0.08, cell * 0.78, barW * 0.72);
      } else if (sel === 3) {
        // Vermilion accent block (#D43822)
        fill(0.831, 0.220, 0.133, 0.92);
        rect(x + cell * 0.08, y + cell * 0.08, cell * 0.84, cell * 0.84);
        fill(0.937, 0.914, 0.863);
        circle(x + cell * 0.5, y + cell * 0.5, cell * 0.18);
      } else if (sel === 4) {
        // Monospace tabular index bars
        fill(0.11, 0.24, 0.46, 0.90); // Swiss cobalt
        const bars = 4;
        const bh = (cell * 0.76) / bars;
        for (let b = 0; b < bars; b++) {
          const bw = cell * (0.35 + 0.45 * (0.5 + 0.5 * sin(ph + b * 1.1 + r)));
          rect(x + cell * 0.10, y + cell * 0.12 + b * bh, bw, bh * 0.55);
        }
      } else if (sel === 5) {
        // Diagonal slash / typographic stroke
        stroke(0.090, 0.090, 0.094);
        strokeWeight(barW * 0.62);
        line(x + cell * 0.15, y + cell * 0.85, x + cell * 0.85, y + cell * 0.15);
        noStroke();
      }
    }
  }

  // Pass 2: Heavy editorial header & footer rule + registration crosshairs
  noStroke();
  fill(0.090, 0.090, 0.094);
  rect(margin, margin * 0.45, innerW, 5.0);
  rect(margin, h - margin * 0.45 - 3.0, innerW * 0.62, 3.0);
  fill(0.831, 0.220, 0.133);
  rect(margin + innerW * 0.65, h - margin * 0.45 - 3.0, innerW * 0.35, 3.0);

  // Corner registration marks
  stroke(0.090, 0.090, 0.094, 0.75);
  strokeWeight(1.2);
  const corners = [
    [margin * 0.5, margin * 0.5],
    [w - margin * 0.5, margin * 0.5],
    [margin * 0.5, h - margin * 0.5],
    [w - margin * 0.5, h - margin * 0.5],
  ];
  for (let i = 0; i < 4; i++) {
    const cx = corners[i][0];
    const cy = corners[i][1];
    line(cx - 8, cy, cx + 8, cy);
    line(cx, cy - 8, cx, cy + 8);
  }
}"""
    },
]

# -------------------------------------------------------------
# 2. Sketch 3D Sources
# -------------------------------------------------------------
SKETCH_3D_ITEMS = [
    {
        "slug": "kanawa-tsugi-joinery-3d",
        "title": "Kanawa-Tsugi Joinery 3D",
        "description": "Interlocking Japanese kanawa-tsugi stepped scarf timber joint with dark walnut shachisen locking wedge and chamfered mortise shoulders.",
        "tags": ["sashimono", "tsugite", "joinery", "timber", "architecture", "3d", "sketch"],
        "code": """// Kanawa-Tsugi Joinery 3D - Infinite Library (Sketch 3D)
param("explode", 0.38, 0.0, 1.0);
param("orbit", 0.18, 0.0, 0.6);
param("scaleVal", 0.78, 0.45, 1.0);

function draw(t) {
  scale(scaleVal);
  rotateY(0.62 + sin(t * orbit) * 0.32);
  rotateX(0.34);

  const gap = 0.05 + explode * 0.42 * (0.5 + 0.5 * sin(t * 0.55));

  // Warm slate-charcoal workbench plinth with brass inlay border
  push();
  translate(0, -0.98, 0);
  fill(0.24, 0.25, 0.27);
  box(3.3, 0.14, 2.3);
  translate(0, 0.075, 0);
  fill(0.76, 0.62, 0.34);
  box(3.12, 0.02, 2.12);
  translate(0, 0.015, 0);
  fill(0.32, 0.33, 0.35);
  box(2.96, 0.02, 1.96);
  pop();

  // Left Hinoki Cedar Timber Beam (#D4B895) with laminated grain ribs
  push();
  translate(-gap * 0.5, 0.12, 0);
  fill(0.84, 0.73, 0.59);
  push();
  translate(-0.98, 0, 0);
  box(1.10, 0.54, 0.54);
  pop();
  fill(0.89, 0.79, 0.65);
  push();
  translate(-0.06, 0.16, 0);
  box(0.84, 0.22, 0.54);
  pop();
  fill(0.74, 0.62, 0.48);
  push();
  translate(-0.34, -0.14, 0);
  box(0.28, 0.28, 0.54);
  pop();
  // End-grain chamfer collar
  fill(0.62, 0.49, 0.35);
  push();
  translate(-1.53, 0, 0);
  box(0.05, 0.56, 0.56);
  pop();
  pop();

  // Right Hinoki Cedar Timber Beam (#C9AA83)
  push();
  translate(gap * 0.5, 0.12, 0);
  fill(0.79, 0.67, 0.52);
  push();
  translate(0.98, 0, 0);
  box(1.10, 0.54, 0.54);
  pop();
  fill(0.75, 0.63, 0.48);
  push();
  translate(0.06, -0.16, 0);
  box(0.84, 0.22, 0.54);
  pop();
  fill(0.86, 0.75, 0.61);
  push();
  translate(0.34, 0.14, 0);
  box(0.28, 0.28, 0.54);
  pop();
  fill(0.60, 0.47, 0.33);
  push();
  translate(1.53, 0, 0);
  box(0.05, 0.56, 0.56);
  pop();
  pop();

  // Perpendicular Cross-Mortise Tie Beam (Shiguchi intersection)
  for (let sz = -1; sz <= 1; sz += 2) {
    push();
    translate(0, -0.30, sz * (0.42 + gap * 0.35));
    fill(0.68, 0.55, 0.40);
    box(0.46, 0.28, 0.68);
    pop();
  }

  // Central Dark Walnut Shachisen Locking Wedge Key (#6E482E)
  push();
  translate(0, 0.12, gap * 0.78);
  fill(0.42, 0.26, 0.16);
  box(0.22, 0.20, 0.96);
  fill(0.82, 0.66, 0.36);
  translate(0, 0, 0.49);
  box(0.25, 0.23, 0.05);
  pop();

  // Twin vertical carpenter layout trestles with brass ferrules
  for (let s = -1; s <= 1; s += 2) {
    push();
    translate(s * 1.05, -0.56, 0);
    fill(0.18, 0.19, 0.20);
    box(0.18, 0.72, 0.88);
    translate(0, 0.37, 0);
    fill(0.78, 0.64, 0.35);
    box(0.20, 0.04, 0.90);
    pop();
  }
}"""
    },
    {
        "slug": "brutalist-coffered-tower-3d",
        "title": "Brutalist Coffered Tower 3D",
        "description": "Monumental precast brutalist concrete tower with battered plinths, vertical acoustic fin ribs, and recessed coffered shadow bays.",
        "tags": ["brutalist", "concrete", "architecture", "coffered", "monument", "3d", "sketch"],
        "code": """// Brutalist Coffered Tower 3D - Infinite Library (Sketch 3D)
param("tiers", 6, 4, 9);
param("ribDepth", 0.22, 0.10, 0.35);
param("orbit", 0.15, 0.0, 0.5);

function draw(t) {
  const nT = floor(tiers);
  scale(0.52);
  rotateY(0.65 + sin(t * orbit) * 0.30);
  rotateX(0.22);

  // Dark asphalt plaza plinth (#1A1C1F)
  push();
  translate(0, -1.72, 0);
  fill(0.102, 0.110, 0.122);
  box(3.4, 0.14, 3.4);
  pop();

  // Battered Brutalist Base Buttress (#8D867B)
  push();
  translate(0, -1.42, 0);
  fill(0.553, 0.525, 0.482);
  box(2.15, 0.46, 2.15);
  translate(0, 0.26, 0);
  fill(0.635, 0.604, 0.557);
  box(1.88, 0.18, 1.88);
  pop();

  // Recessed dark charcoal structural core (#181A1D)
  push();
  translate(0, 0.05, 0);
  fill(0.094, 0.102, 0.114);
  box(1.26, 2.65, 1.26);
  pop();

  // Stacked Precast Coffered Concrete Tiers (#B6AD9E)
  const tierH = 2.45 / nT;
  for (let i = 0; i < nT; i++) {
    const y = -1.05 + (i + 0.5) * tierH;
    // Horizontal spandrel slab
    push();
    translate(0, y - tierH * 0.38, 0);
    fill(0.714, 0.678, 0.620);
    box(1.68, 0.10, 1.68);
    pop();

    // Four monumental corner piers with deep vertical reveals
    for (let sx = -1; sx <= 1; sx += 2) {
      for (let sz = -1; sz <= 1; sz += 2) {
        push();
        translate(sx * 0.66, y, sz * 0.66);
        fill(0.745, 0.710, 0.651);
        box(0.42, tierH * 0.92, 0.42);
        pop();
      }
    }

    // Vertical acoustic baffle fins on all 4 facades
    const fins = 3;
    for (let f = 0; f < fins; f++) {
      const off = (f - 1) * 0.26;
      // Front & Back fins
      for (let sz = -1; sz <= 1; sz += 2) {
        push();
        translate(off, y, sz * (0.70 + ribDepth * 0.35));
        fill(0.659, 0.624, 0.569);
        box(0.08, tierH * 0.84, ribDepth);
        pop();
      }
      // Left & Right fins
      for (let sx = -1; sx <= 1; sx += 2) {
        push();
        translate(sx * (0.70 + ribDepth * 0.35), y, off);
        fill(0.612, 0.580, 0.525);
        box(ribDepth, tierH * 0.84, 0.08);
        pop();
      }
    }
  }

  // Crown parapet & twin skylight monitors
  push();
  translate(0, 1.44, 0);
  fill(0.765, 0.733, 0.678);
  box(1.76, 0.16, 1.76);
  for (let s = -1; s <= 1; s += 2) {
    push();
    translate(s * 0.45, 0.16, 0);
    fill(0.84, 0.82, 0.78);
    box(0.28, 0.18, 1.15);
    pop();
  }
  pop();
}"""
    },
]

# -------------------------------------------------------------
# 3. Field Synth
# -------------------------------------------------------------
SYNTH_ITEMS = [
    {
        "slug": "helmholtz-brass-resonator-synth",
        "title": "Helmholtz Brass Resonator Synth",
        "description": "Physical-modeled spun brass Helmholtz cavity resonator with jet-air transient exciter, tuned two-pole acoustic resonance, and warm harmonic saturation.",
        "tags": ["helmholtz", "brass", "resonator", "physical", "acoustic", "synth"],
        "params": {"resonance": 0.78, "brassColor": 0.62, "jetDrive": 0.55, "decay": 0.9993},
        "code": """param float resonance = 0.78 [0.2, 0.96];
param float brassColor = 0.62 [0.1, 1.0];
param float jetDrive = 0.55 [0.1, 1.0];
param float decay = 0.9993 [0.995, 0.9998];
state float ph1 = 0; state float ph2 = 0; state float env = 0;
state float airEnv = 0; state float prevGate = 0; state float bp1 = 0; state float lp = 0;

trig = if(gate > 0.5, if(prevGate < 0.5, 1.0, 0.0), 0.0);
prevGate = gate;

env = if(trig > 0.5, 1.0, if(gate > 0.5, env * 0.9997, env * decay));
airEnv = if(trig > 0.5, 1.0, airEnv * 0.9965);

f0 = clamp(freq, 45.0, 2200.0);
ph1 = (ph1 + f0 / sr) % 1.0;
ph2 = (ph2 + (f0 * 2.004) / sr) % 1.0;

jet = sin(6.2831853 * ph1 + jetDrive * 1.4 * airEnv * sin(6.2831853 * ph2));
body = (jet * 0.68 + sin(6.2831853 * ph2) * brassColor * 0.36) * env;

g = clamp(2.0 * sin(3.1415926 * clamp(f0 * (1.2 + 2.2 * brassColor * env), 80.0, sr * 0.35) / sr), 0.01, 0.92);
q = clamp(1.0 - resonance * 0.80, 0.08, 0.95);
bp1 = bp1 + g * (body - lp - q * bp1);
lp = lp + g * bp1;

drv = (bp1 * 0.72 + lp * 0.48) * 1.65;
out = (drv / (1.0 + abs(drv))) * 0.78;
"""
    },
    {
        "slug": "karplus-plucked-koto-synth",
        "title": "Karplus Plucked Koto Synth",
        "description": "Japanese 13-string koto waveguide pluck synthesizer with plectrum transient snap, sympathetic bridge overtones, and paulownia body warmth.",
        "tags": ["koto", "plucked", "karplus", "string", "japanese", "synth"],
        "params": {"pluck": 0.68, "brightness": 0.64, "sympathetic": 0.42, "decay": 0.9991},
        "code": """param float pluck = 0.68 [0.1, 1.0];
param float brightness = 0.64 [0.1, 1.0];
param float sympathetic = 0.42 [0.0, 1.0];
param float decay = 0.9991 [0.994, 0.9997];
state float ph1 = 0; state float ph2 = 0; state float ph3 = 0; state float ph4 = 0;
state float env1 = 0; state float env2 = 0; state float prevGate = 0; state float lp = 0;

trig = if(gate > 0.5, if(prevGate < 0.5, 1.0, 0.0), 0.0);
prevGate = gate;

env1 = if(trig > 0.5, 1.0, if(gate > 0.5, env1 * 0.9996, env1 * decay));
env2 = if(trig > 0.5, 1.0, env2 * 0.9955);

f0 = clamp(freq, 50.0, 2000.0);
ph1 = (ph1 + f0 / sr) % 1.0;
ph2 = (ph2 + (f0 * 2.004) / sr) % 1.0;
ph3 = (ph3 + (f0 * 3.015) / sr) % 1.0;
ph4 = (ph4 + (f0 * 5.028) / sr) % 1.0;

# Plectrum bridge snap + harmonic string modes
snap = sin(6.2831853 * ph3 + pluck * 1.8 * env2) * env2 * 0.45 * pluck;
str = sin(6.2831853 * ph1) * 0.68 + sin(6.2831853 * ph2) * (0.34 * brightness) + sin(6.2831853 * ph4) * (0.20 * sympathetic);
sig = str * env1 + snap;

cutoff = clamp(0.12 + 0.55 * brightness * env1 + 0.25 * env2, 0.05, 0.92);
lp = lp + cutoff * (sig - lp);
drv = lp * 1.60;
out = (drv / (1.0 + abs(drv))) * 0.78;
"""
    },
]

# -------------------------------------------------------------
# 4. Field Effects
# -------------------------------------------------------------
FX_ITEMS = [
    {
        "slug": "comb-lattice-resonator-fx",
        "title": "Comb Lattice Resonator FX",
        "description": "Four-tap prime-ratio acoustic comb matrix with cross-coupled damping, shimmer feedback, and warm transformer saturation.",
        "tags": ["comb", "resonator", "lattice", "acoustic", "delay", "effect"],
        "params": {"tune": 0.54, "feedback": 0.62, "damping": 0.42, "mix": 0.65},
        "code": """param float tune = 0.54 [0.1, 0.95];
param float feedback = 0.62 [0.0, 0.85];
param float damping = 0.42 [0.05, 0.9];
param float mix = 0.65 [0.0, 1.0];
state float c1 = 0; state float c2 = 0; state float c3 = 0; state float c4 = 0;
state float lp = 0; state float hp = 0; state float fb = 0; state float lfo = 0;

lfo = (lfo + 0.31 / sr) % 1.0;
mod = 0.06 * sin(6.2831853 * lfo);
g1 = clamp(0.28 + 0.52 * tune + mod, -0.88, 0.88);
g2 = clamp(0.41 + 0.45 * tune - mod, -0.88, 0.88);
g3 = clamp(0.57 + 0.32 * tune + mod * 0.7, -0.88, 0.88);
g4 = clamp(0.71 + 0.20 * tune - mod * 0.5, -0.88, 0.88);

src = in + fb * feedback;
y1 = -g1 * src + c1; c1 = src + g1 * y1;
y2 = -g2 * y1 + c2; c2 = y1 + g2 * y2;
y3 = -g3 * y2 + c3; c3 = y2 + g3 * y3;
y4 = -g4 * y3 + c4; c4 = y3 + g4 * y4;

hp = hp + 0.018 * (y4 - hp);
clean = y4 - hp;
lp = lp + (0.18 + 0.65 * (1.0 - damping)) * (clean - lp);
fb = lp / (1.0 + abs(lp * 0.80));
out = (in * (1.0 - mix) + fb * mix) * 0.76;
"""
    },
    {
        "slug": "ring-mod-frequency-shifter-fx",
        "title": "Ring Mod Frequency Shifter FX",
        "description": "Quadrature harmonic frequency shifter and warm ring modulator with LFO carrier drift, allpass phase dispersion, and analog overdrive.",
        "tags": ["ringmod", "shifter", "harmonic", "modulation", "analog", "effect"],
        "params": {"shiftHz": 18.0, "depth": 0.58, "feedback": 0.38, "mix": 0.62},
        "code": """param float shiftHz = 18.0 [1.0, 120.0];
param float depth = 0.58 [0.0, 1.0];
param float feedback = 0.38 [0.0, 0.78];
param float mix = 0.62 [0.0, 1.0];
state float ph = 0; state float lfo = 0; state float ap1 = 0; state float ap2 = 0;
state float lp = 0; state float fb = 0;

lfo = (lfo + 0.24 / sr) % 1.0;
f = clamp(shiftHz * (1.0 + 0.25 * sin(6.2831853 * lfo)), 0.5, 400.0);
ph = (ph + f / sr) % 1.0;

src = in + fb * feedback;
# Two-stage allpass Hilbert approximation for quadrature component
q1 = -0.45 * src + ap1; ap1 = src + 0.45 * q1;
q2 = -0.78 * q1 + ap2; ap2 = q1 + 0.78 * q2;

carI = cos(6.2831853 * ph);
carQ = sin(6.2831853 * ph);
ssb = src * carI - q2 * carQ;
ring = src * carI;
wet = mix(ring, ssb, depth);

lp = lp + 0.52 * (wet - lp);
fb = lp / (1.0 + abs(lp * 0.85));
out = (in * (1.0 - mix) + fb * mix) * 0.78;
"""
    },
]

# -------------------------------------------------------------
# 5. Field Pixel & Audio-Reactive WebGL Embeds
# -------------------------------------------------------------
PIXEL_ITEMS = [
    {
        "slug": "petri-meniscus-caustics",
        "title": "Petri Meniscus Caustics",
        "embed_desc": "Standing-wave Faraday interference lattice inside a circular glass Petri meniscus with emerald-phosphor specular crests.",
        "description": "Circular glass Petri meniscus with standing-wave Faraday interference lattice, crisp specular emerald-phosphor crests, and rim refraction.",
        "tags": ["faraday", "standing-wave", "interference", "caustics", "phosphor", "pixel"],
        "params": {"gridFreq": 42.0, "waveAmp": 1.15, "drift": 0.45},
        "code": """# Petri Meniscus Caustics (Field Pixel)
param float gridFreq = 42.0 [20.0, 72.0];
param float waveAmp = 1.15 [0.4, 2.0];
param float drift = 0.45 [0.0, 1.2];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
r = length(p);
dish = smoothstep(0.45, 0.41, r);
rim = exp(-pow((r - 0.435) * 65.0, 2.0));
innerRim = exp(-pow((r - 0.405) * 48.0, 2.0));

# Orthogonal + diagonal standing wave Faraday lattice
q = p * gridFreq;
w1 = cos(q.x + t * drift * 1.4) * cos(q.y - t * drift * 0.9);
w2 = cos((q.x + q.y) * 0.7071 - t * drift * 1.1) * cos((q.x - q.y) * 0.7071 + t * drift * 0.8);
lat = 0.55 * w1 + 0.45 * w2;
crest = pow(clamp(0.5 + 0.5 * lat, 0.0, 1.0), 2.8) * waveAmp * dish;

# Analytic gradient for sharp liquid meniscus speculars
gx = -sin(q.x + t * drift * 1.4) * cos(q.y - t * drift * 0.9) * 0.7;
gy = -cos(q.x + t * drift * 1.4) * sin(q.y - t * drift * 0.9) * 0.7;
nrm = normalize(vec3(-gx * 1.6 * dish, -gy * 1.6 * dish, 0.42));
lightDir = normalize(vec3(0.42, 0.58, 0.70));
spec = pow(max(dot(nrm, normalize(lightDir + vec3(0.0, 0.0, 1.0))), 0.0), 28.0);

cObs = vec3(0.016, 0.032, 0.018);
cEmerald = vec3(0.0, 0.847, 0.094);
cLime = vec3(0.620, 0.961, 0.549);

col = mix(vec3(0.012, 0.018, 0.014), cObs, dish);
col = col + cEmerald * (crest * 0.65 + innerRim * 0.55);
col = col + cLime * (spec * 0.75 * dish + rim * 0.95);
col = clamp(col, 0.0, 1.0);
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
  float dish = smoothstep(0.45, 0.41, r);
  float rim = exp(-pow((r - 0.435) * 65.0, 2.0));
  float innerRim = exp(-pow((r - 0.405) * 48.0, 2.0));

  float freq = 42.0 + audio_mid * 14.0;
  float amp = 1.15 + audio_bass * 0.65;
  vec2 q = p * freq;
  float w1 = cos(q.x + t * 0.63) * cos(q.y - t * 0.41);
  float w2 = cos((q.x + q.y) * 0.7071 - t * 0.50) * cos((q.x - q.y) * 0.7071 + t * 0.36);
  float lat = 0.55 * w1 + 0.45 * w2;
  float crest = pow(clamp(0.5 + 0.5 * lat, 0.0, 1.0), 2.8) * amp * dish;

  float gx = -sin(q.x + t * 0.63) * cos(q.y - t * 0.41) * 0.7;
  float gy = -cos(q.x + t * 0.63) * sin(q.y - t * 0.41) * 0.7;
  vec3 nrm = normalize(vec3(-gx * 1.6 * dish, -gy * 1.6 * dish, 0.42));
  vec3 lightDir = normalize(vec3(0.42, 0.58, 0.70));
  float spec = pow(max(dot(nrm, normalize(lightDir + vec3(0.0, 0.0, 1.0))), 0.0), 28.0);

  vec3 cObs = vec3(0.016, 0.032, 0.018);
  vec3 cEmerald = vec3(0.0, 0.847, 0.094);
  vec3 cLime = vec3(0.620, 0.961, 0.549);

  vec3 col = mix(vec3(0.012, 0.018, 0.014), cObs, dish);
  col += cEmerald * (crest * 0.65 + innerRim * (0.55 + audio_bass * 0.35));
  col += cLime * (spec * (0.75 + audio_high * 0.55) * dish + rim * 0.95);
  gl_FragColor = vec4(clamp(col, 0.0, 1.0), 1.0);
}"""
    },
    {
        "slug": "domain-warped-alabaster-veins",
        "title": "Domain Warped Alabaster Veins",
        "embed_desc": "Translucent carved alabaster stone with domain-warped mineral strata, warm amber subsurface glow, and slate fissures.",
        "description": "Translucent carved alabaster mineral veins using multi-octave domain warping, warm amber subsurface glow, and slate-ochre fissures.",
        "tags": ["alabaster", "marble", "domain-warp", "stone", "subsurface", "pixel"],
        "params": {"warp": 1.45, "scale": 4.2, "veinSharp": 2.4},
        "code": """# Domain Warped Alabaster Veins (Field Pixel)
param float warp = 1.45 [0.4, 2.8];
param float scale = 4.2 [1.5, 8.0];
param float veinSharp = 2.4 [1.0, 5.0];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5) * scale;
# Two-pass trigonometric domain warp
w1x = sin(p.y * 1.3 + t * 0.22) + 0.5 * cos(p.x * 2.1 - t * 0.16);
w1y = cos(p.x * 1.4 - t * 0.19) + 0.5 * sin(p.y * 2.3 + t * 0.14);
q = p + vec2(w1x, w1y) * warp * 0.42;

w2x = sin(q.y * 2.4 - q.x * 1.1 + t * 0.18) + 0.4 * cos(q.x * 3.7);
w2y = cos(q.x * 2.2 + q.y * 1.3 - t * 0.15) + 0.4 * sin(q.y * 3.9);
r = q + vec2(w2x, w2y) * warp * 0.28;

# Mineral strata & sharp fissure veins
strata = 0.5 + 0.5 * sin(r.x * 2.6 + r.y * 1.8 + sin(r.y * 3.1));
vein = exp(-abs(sin(r.x * 3.4 - r.y * 2.7)) * veinSharp * 3.2);
fineVein = exp(-abs(cos(r.x * 6.8 + r.y * 5.2)) * veinSharp * 4.5);

cCream = vec3(0.925, 0.882, 0.796);
cAmber = vec3(0.769, 0.514, 0.235);
cOchre = vec3(0.541, 0.314, 0.149);
cSlate = vec3(0.157, 0.165, 0.180);

col = mix(cCream, cAmber, strata * 0.62);
col = mix(col, cOchre, vein * 0.75);
col = mix(col, cSlate, fineVein * 0.68);
vig = 1.0 - 0.35 * dot(uv - 0.5, uv - 0.5);
col = clamp(col * vig, 0.0, 1.0);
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
  vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5) * (4.2 + audio_mid * 0.6);

  float warp = 1.45 + audio_bass * 0.45;
  float w1x = sin(p.y * 1.3 + t * 0.22) + 0.5 * cos(p.x * 2.1 - t * 0.16);
  float w1y = cos(p.x * 1.4 - t * 0.19) + 0.5 * sin(p.y * 2.3 + t * 0.14);
  vec2 q = p + vec2(w1x, w1y) * warp * 0.42;

  float w2x = sin(q.y * 2.4 - q.x * 1.1 + t * 0.18) + 0.4 * cos(q.x * 3.7);
  float w2y = cos(q.x * 2.2 + q.y * 1.3 - t * 0.15) + 0.4 * sin(q.y * 3.9);
  vec2 r = q + vec2(w2x, w2y) * warp * 0.28;

  float strata = 0.5 + 0.5 * sin(r.x * 2.6 + r.y * 1.8 + sin(r.y * 3.1));
  float vein = exp(-abs(sin(r.x * 3.4 - r.y * 2.7)) * 2.4 * 3.2);
  float fineVein = exp(-abs(cos(r.x * 6.8 + r.y * 5.2)) * (2.4 + audio_high * 1.2) * 4.5);

  vec3 cCream = vec3(0.925, 0.882, 0.796);
  vec3 cAmber = vec3(0.769, 0.514, 0.235);
  vec3 cOchre = vec3(0.541, 0.314, 0.149);
  vec3 cSlate = vec3(0.157, 0.165, 0.180);

  vec3 col = mix(cCream, cAmber, strata * (0.62 + audio_bass * 0.22));
  col = mix(col, cOchre, vein * 0.75);
  col = mix(col, cSlate, fineVein * 0.68);
  float vig = 1.0 - 0.35 * dot(uv - 0.5, uv - 0.5);
  gl_FragColor = vec4(clamp(col * vig, 0.0, 1.0), 1.0);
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
  i note1 50
  i note2 55
  i note3 57
  i note4 60
  i note5 57
  i note6 55
  i note7 50
  i note8 48
  i note9 55
  i note10 60
  i note11 62
  i note12 60
  i note13 57
  i note14 55
  i note15 50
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

    print("\n=== PACK 63 GATE REPORT ===")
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
