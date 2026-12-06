#!/usr/bin/env python3
"""Build and Gate Runner for Creative Expansion Pack 70.
Generates 10 items across the 5 core creative families:
1. Sketch 2D (swiss-musica-viva-grid, guilloche-rose-engine-dial)
2. Sketch 3D (frei-otto-tensile-mast-3d, candela-hypar-groin-vault-3d)
3. Field Synth (marimba-rosewood-resonator-synth, theremin-heterodyne-glide-synth)
4. Field Effects (lexicon-224-bloom-tank-fx, dimension-d-spatial-chorus-fx)
5. Field Pixel & Embeds (newtons-rings-lens-gap, talbot-carpet-diffraction)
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

TMP_DIR = "/tmp/pack70_build"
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
        "slug": "swiss-musica-viva-grid",
        "title": "Swiss Musica Viva Grid",
        "description": "Josef Muller-Brockmann inspired Swiss modernist poster system combining eccentric concentric ink arcs, a 12-column typographic grid, and diagonal primary-color harmonic intervals.",
        "tags": ["swiss", "modernist", "grid", "typography", "arcs", "bauhaus", "sketch"],
        "code": """// Swiss Musica Viva Grid - Infinite Library (Sketch 2D)
param("arcs", 7, 3, 12);
param("tilt", 0.785, 0.2, 1.3);
param("tempo", 0.25, 0.0, 1.0);
param("density", 14, 6, 24);

function draw(t) {
  // Warm archival cotton paper ground (#F5F3EC)
  background(0.961, 0.953, 0.925);
  const w = width;
  const h = height;

  // 12-column Swiss modular grid hairlines
  strokeWeight(1.0);
  stroke(0.76, 0.75, 0.72, 0.42);
  const cols = 12;
  const margin = w * 0.065;
  const gw = (w - 2 * margin) / cols;
  for (let i = 0; i <= cols; i++) {
    const x = margin + i * gw;
    line(x, margin, x, h - margin);
  }
  for (let j = 0; j <= cols; j++) {
    const y = margin + j * gw;
    line(margin, y, w - margin, y);
  }

  // Eccentric concentric ink arcs (Beethoven 1955 motif)
  const px = w * 0.68;
  const py = h * 0.62;
  const nArcs = Math.floor(arcs);
  noFill();
  for (let i = 0; i < nArcs; i++) {
    const u = i / max(1, nArcs - 1);
    const rad = w * (0.14 + u * 0.62);
    const thick = w * (0.014 + (i % 3) * 0.016);
    const a0 = -2.35 + sin(t * tempo + i * 0.6) * 0.22 + i * 0.19;
    const span = 1.65 + (i % 2) * 0.95;

    strokeWeight(thick);
    stroke(0.067, 0.071, 0.078, 0.95);
    beginShape();
    const segs = 48;
    for (let s = 0; s <= segs; s++) {
      const a = a0 + (s / segs) * span;
      vertex(px + cos(a) * rad, py + sin(a) * rad);
    }
    endShape();

    // Fine white/paper hair-arc divider
    strokeWeight(1.5);
    stroke(0.961, 0.953, 0.925, 0.9);
    beginShape();
    for (let s = 0; s <= segs; s++) {
      const a = a0 + (s / segs) * span;
      vertex(px + cos(a) * (rad + thick * 0.55), py + sin(a) * (rad + thick * 0.55));
    }
    endShape();
  }

  // Diagonal Musica Viva 1959 harmonic square intervals
  noStroke();
  const palette = [
    [0.851, 0.161, 0.110], // Vermilion red
    [0.114, 0.510, 0.847], // Cobalt blue
    [0.949, 0.863, 0.141], // Cadmium yellow
    [0.067, 0.071, 0.078]  // Zurich ink
  ];
  const nBlocks = Math.floor(density);
  push();
  translate(w * 0.42, h * 0.46);
  rotate(-tilt);
  for (let k = 0; k < nBlocks; k++) {
    const row = k % 4;
    const colIdx = Math.floor(k / 4);
    const bx = (colIdx - 1.5) * w * 0.115 + sin(t * tempo * 1.3 + k) * w * 0.015;
    const by = (row - 1.5) * w * 0.085;
    const sz = w * (0.026 + (k % 3) * 0.010);
    const c = palette[(k * 3 + row) % palette.length];
    fill(c[0], c[1], c[2], 0.94);
    rect(bx - sz * 0.5, by - sz * 0.5, sz, sz);
  }
  pop();

  // Asymmetric lower-left typographic rule bars
  const barX = margin;
  const barY = h * 0.72;
  const barWidths = [0.28, 0.19, 0.24, 0.14, 0.22];
  for (let b = 0; b < barWidths.length; b++) {
    fill(b === 0 ? 0.851 : 0.067, b === 0 ? 0.161 : 0.071, b === 0 ? 0.110 : 0.078, 0.92);
    rect(barX, barY + b * h * 0.032, w * barWidths[b], h * (b === 0 ? 0.016 : 0.008));
  }
}""",
    },
    {
        "slug": "guilloche-rose-engine-dial",
        "title": "Guilloche Rose Engine Dial",
        "description": "Horological Breguet rose-engine guilloche dial with Prussian-slate plate, nested epitrochoid silver-platinum rosettes, and an off-center brass sub-seconds chapter ring.",
        "tags": ["guilloche", "horology", "watch", "lathe", "moire", "engraving", "sketch"],
        "code": """// Guilloche Rose Engine Dial - Infinite Library (Sketch 2D)
param("lobes", 18, 8, 32);
param("rings", 16, 8, 24);
param("eccentricity", 0.016, 0.006, 0.032);
param("sweep", 0.18, 0.0, 0.8);

function draw(t) {
  // Deep Prussian-slate dial plate (#182028)
  background(0.094, 0.125, 0.157);
  const w = width;
  const h = height;
  const cx = w * 0.5;
  const cy = h * 0.5;
  const R = min(w, h) * 0.43;

  // Recessed satin chapter ring
  noStroke();
  fill(0.125, 0.165, 0.208);
  circle(cx, cy, R * 1.98);
  fill(0.082, 0.110, 0.140);
  circle(cx, cy, R * 1.72);

  // Nested rose-engine epitrochoid guilloche rosettes
  noFill();
  const nRings = Math.floor(rings);
  const nLobes = Math.floor(lobes);
  const segs = 220;
  for (let r = 0; r < nRings; r++) {
    const u = r / max(1, nRings - 1);
    const baseR = R * (0.14 + u * 0.68);
    const amp = R * eccentricity * (0.45 + 0.55 * sin(u * PI));
    const phase = (r % 2) * (PI / nLobes) + t * sweep * (r % 2 === 0 ? 1 : -1);

    strokeWeight(1.15);
    stroke(0.78 + 0.12 * u, 0.82 + 0.10 * u, 0.86 + 0.08 * u, 0.68);
    beginShape();
    for (let i = 0; i <= segs; i++) {
      const a = (i / segs) * TAU;
      const rad = baseR + amp * sin(nLobes * a + phase) + amp * 0.35 * cos(nLobes * 2.0 * a - phase);
      vertex(cx + cos(a) * rad, cy + sin(a) * rad);
    }
    endShape();
  }

  // Outer brass-gold minute & hour chapter ticks (#C8A258)
  for (let m = 0; m < 60; m++) {
    const a = (m / 60) * TAU - PI * 0.5;
    const isHour = (m % 5) === 0;
    const r0 = R * (isHour ? 0.85 : 0.90);
    const r1 = R * 0.96;
    strokeWeight(isHour ? 3.2 : 1.1);
    stroke(0.784, 0.635, 0.345, isHour ? 0.95 : 0.65);
    line(cx + cos(a) * r0, cy + sin(a) * r0, cx + cos(a) * r1, cy + sin(a) * r1);
  }

  // Outer brushed bezel ring
  noFill();
  strokeWeight(2.4);
  stroke(0.784, 0.635, 0.345, 0.85);
  circle(cx, cy, R * 1.97);
  strokeWeight(1.2);
  stroke(0.831, 0.863, 0.890, 0.55);
  circle(cx, cy, R * 1.72);

  // Off-center sub-seconds dial at 6 o'clock
  const sx = cx;
  const sy = cy + R * 0.40;
  const sR = R * 0.26;
  fill(0.075, 0.098, 0.125, 0.95);
  stroke(0.784, 0.635, 0.345, 0.9);
  strokeWeight(1.8);
  circle(sx, sy, sR * 2.0);

  // Sub-dial fine cross-weave guilloche
  strokeWeight(0.85);
  stroke(0.65, 0.72, 0.78, 0.45);
  for (let g = -5; g <= 5; g++) {
    const off = (g / 6) * sR * 0.85;
    const span = sqrt(max(0.0, sR * sR * 0.88 - off * off));
    line(sx - span, sy + off, sx + span, sy + off);
    line(sx + off, sy - span, sx + off, sy + span);
  }

  // Brass sub-seconds hand & central Breguet moon-tip hands
  const secA = t * 0.8 - PI * 0.5;
  strokeWeight(2.0);
  stroke(0.784, 0.635, 0.345, 0.98);
  line(sx, sy, sx + cos(secA) * sR * 0.78, sy + sin(secA) * sR * 0.78);

  const minA = t * 0.14 - PI * 0.35;
  strokeWeight(4.0);
  stroke(0.90, 0.93, 0.96, 0.96);
  line(cx - cos(minA) * R * 0.12, cy - sin(minA) * R * 0.12, cx + cos(minA) * R * 0.72, cy + sin(minA) * R * 0.72);
  fill(0.784, 0.635, 0.345);
  noStroke();
  circle(cx, cy, R * 0.055);
}""",
    },
]

# -------------------------------------------------------------
# 2. Sketch 3D Sources
# -------------------------------------------------------------
SKETCH_3D_ITEMS = [
    {
        "slug": "frei-otto-tensile-mast-3d",
        "title": "Frei Otto Tensile Mast 3D",
        "description": "Frei Otto Munich Olympic tensioned cable-net hyperbolic saddle membrane suspended from twin tilted tubular steel masts with cast clamp nodes and concrete abutments.",
        "tags": ["frei-otto", "tensile", "membrane", "architecture", "cables", "saddle", "3d"],
        "code": """// Frei Otto Tensile Mast 3D - Infinite Library (Sketch 3D)
param("grid", 9, 5, 13);
param("spin", 0.18, 0.0, 0.6);
param("pitch", 0.62, 0.25, 0.95);

function draw(t) {
  rotateX(pitch);
  rotateZ(t * spin + 0.55);

  // Dark slate site plinth
  push();
  translate(0, 0, -0.78);
  fill(0.14, 0.17, 0.20);
  box(2.7, 2.7, 0.08);
  pop();

  // Four concrete anchor abutments at corners
  const anchors = [[-1.05, -1.05], [1.05, -1.05], [-1.05, 1.05], [1.05, 1.05]];
  for (let i = 0; i < anchors.length; i++) {
    push();
    translate(anchors[i][0], anchors[i][1], -0.66);
    fill(0.55, 0.58, 0.60);
    box(0.22, 0.22, 0.18);
    pop();
  }

  // Twin tilted tubular steel masts
  const mastPos = [[-0.58, 0.0], [0.58, 0.0]];
  for (let m = 0; m < 2; m++) {
    push();
    translate(mastPos[m][0], mastPos[m][1], 0.08);
    rotateY(m === 0 ? -0.18 : 0.18);
    fill(0.76, 0.80, 0.84);
    cylinder(0.042, 1.65);
    // Cast steel crown collar
    translate(0, 0, 0.82);
    fill(0.28, 0.32, 0.36);
    sphere(0.075);
    pop();
  }

  // Hyperbolic paraboloid cable-net membrane: z = 0.28 * (x^2 - y^2) + 0.12
  const n = Math.floor(grid);
  const span = 1.85;
  const step = span / (n - 1);

  for (let i = 0; i < n; i++) {
    const x = -span * 0.5 + i * step;
    for (let j = 0; j < n; j++) {
      const y = -span * 0.5 + j * step;
      const z = 0.26 * (x * x - y * y) + 0.10;

      // Cast steel clamp node & translucent acrylic panel dot
      push();
      translate(x, y, z);
      fill(0.72, 0.84, 0.94);
      sphere(0.028);
      pop();

      // X-direction cable rib
      if (i < n - 1) {
        const nx = x + step;
        const nz = 0.26 * (nx * nx - y * y) + 0.10;
        const mx = (x + nx) * 0.5;
        const mz = (z + nz) * 0.5;
        const dx = nx - x;
        const dz = nz - z;
        const segLen = Math.sqrt(dx * dx + dz * dz);
        const tiltY = Math.atan2(dz, dx);
        push();
        translate(mx, y, mz);
        rotateY(-tiltY);
        fill(0.22, 0.26, 0.30);
        box(segLen, 0.014, 0.014);
        pop();
      }

      // Y-direction cable rib
      if (j < n - 1) {
        const ny = y + step;
        const nz = 0.26 * (x * x - ny * ny) + 0.10;
        const my = (y + ny) * 0.5;
        const mz = (z + nz) * 0.5;
        const dy = ny - y;
        const dz = nz - z;
        const segLen = Math.sqrt(dy * dy + dz * dz);
        const tiltX = Math.atan2(dz, dy);
        push();
        translate(x, my, mz);
        rotateX(tiltX);
        fill(0.45, 0.54, 0.62);
        box(0.014, segLen, 0.014);
        pop();
      }
    }
  }
}""",
    },
    {
        "slug": "candela-hypar-groin-vault-3d",
        "title": "Candela Hypar Groin Vault 3D",
        "description": "Felix Candela Los Manantiales eight-petal intersecting thin-shell concrete hyperbolic paraboloid groined vault over dark steel glazing mullions.",
        "tags": ["candela", "hypar", "concrete", "vault", "architecture", "shell", "3d"],
        "code": """// Candela Hypar Groin Vault 3D - Infinite Library (Sketch 3D)
param("petals", 8, 6, 10);
param("spin", 0.16, 0.0, 0.5);
param("pitch", 0.68, 0.3, 0.95);

function draw(t) {
  rotateX(pitch);
  rotateZ(t * spin + 0.35);

  // Terrazzo & slate circular plaza plinth
  push();
  translate(0, 0, -0.76);
  fill(0.16, 0.18, 0.20);
  cylinder(1.38, 0.08);
  pop();

  const nPetals = Math.floor(petals);
  const rings = 9;
  const arcs = 7;

  // Eight intersecting thin-shell concrete hypar petals
  for (let p = 0; p < nPetals; p++) {
    const baseA = (p / nPetals) * TAU;
    push();
    rotateZ(baseA);

    for (let r = 0; r < rings; r++) {
      const u = (r + 0.5) / rings; // radial 0..1
      const rad = 0.16 + u * 0.98;
      // Hypar arch profile rising toward outer cantilevered lip
      const archRise = 0.56 * Math.sin(u * Math.PI * 0.85) + 0.18 * u * u;

      for (let a = -arcs; a <= arcs; a++) {
        const v = a / arcs; // -1..1 across petal width
        const halfSpread = (Math.PI / nPetals) * (0.25 + 0.75 * u);
        const theta = v * halfSpread;
        const z = -0.35 + archRise - 0.34 * v * v * (0.35 + 0.65 * u);

        const px = Math.cos(theta) * rad;
        const py = Math.sin(theta) * rad;

        push();
        translate(px, py, z);
        rotateZ(theta);
        rotateY(-0.35 * Math.cos(u * Math.PI));
        // Warm whitewashed shell concrete
        const shade = 0.86 + 0.06 * (1.0 - Math.abs(v));
        fill(shade, shade - 0.02, shade - 0.05);
        box(0.13, 0.11 * (0.35 + 0.65 * u), 0.028);
        pop();
      }
    }

    // Dark steel glazing mullion under each groin
    for (let m = -2; m <= 2; m++) {
      const ma = m * (Math.PI / (nPetals * 3.2));
      const mr = 0.86;
      push();
      translate(Math.cos(ma) * mr, Math.sin(ma) * mr, -0.46);
      fill(0.14, 0.16, 0.18);
      box(0.022, 0.022, 0.52);
      pop();
    }

    pop();
  }

  // Central oculus compression ring
  push();
  translate(0, 0, -0.34);
  fill(0.28, 0.30, 0.32);
  torus(0.16, 0.028);
  pop();
}""",
    },
]

# -------------------------------------------------------------
# 3. Field Synth Sources (domain: sample)
# -------------------------------------------------------------
SYNTH_ITEMS = [
    {
        "slug": "marimba-rosewood-resonator-synth",
        "title": "Marimba Rosewood Resonator Synth",
        "description": "Honduran rosewood concert marimba synthesizer modeling 1:3.98:9.24 tuned bar modes, felt mallet transient, and quarter-wave brass resonator warmth.",
        "tags": ["marimba", "rosewood", "mallet", "resonator", "idiophone", "acoustic", "synth"],
        "params": {"mallet": 0.62, "overtone": 0.58, "decay": 0.64, "resonator": 0.78},
        "code": """# Marimba Rosewood Resonator Synth (Field Synth)
param float mallet = 0.62 [0.1, 1.0];
param float overtone = 0.58 [0.1, 1.0];
param float decay = 0.64 [0.15, 0.95];
param float resonator = 0.78 [0.2, 1.0];

state float p1 = 0; state float p2 = 0; state float p3 = 0;
state float env = 0; state float tr = 0; state float pg = 0;
state float lp = 0;

if (gate > 0.5 && pg <= 0.5) { env = 1.0; tr = 1.0; p1 = 0; p2 = 0; p3 = 0; }
pg = gate;
if (gate > 0.5) { env = env * (0.99988 - 0.00016 * (1.0 - decay)); } else { env = env * 0.9992; }
tr = tr * 0.988;

p1 = (p1 + freq / sr) % 1.0;
p2 = (p2 + (freq * 3.98) / sr) % 1.0;
p3 = (p3 + (freq * 9.24) / sr) % 1.0;

fund = sin(6.2831853 * p1) * 0.78 * resonator;
fourth = sin(6.2831853 * p2) * 0.36 * overtone * env;
ninth = sin(6.2831853 * p3 + 0.35 * tr * mallet) * 0.24 * mallet * tr;

raw = (fund + fourth + ninth) * (1.0 + 0.48 * tr * mallet);
lp = lp + clamp(0.20 + 0.50 * tr * mallet, 0.14, 0.78) * (raw - lp);
sat = lp / (1.0 + abs(lp * 0.50));
out = clamp(sat * (0.08 + 0.92 * env) * 0.85, -0.92, 0.92);
""",
    },
    {
        "slug": "theremin-heterodyne-glide-synth",
        "title": "Theremin Heterodyne Glide Synth",
        "description": "RCA heterodyne beating-oscillator theremin voice with smooth pitch portamento glide, hand-vibrato modulation, triode even-harmonic warmth, and vocal formant shaping.",
        "tags": ["theremin", "heterodyne", "glide", "vibrato", "triode", "electronic", "synth"],
        "params": {"glide": 0.48, "vibrato": 0.54, "warmth": 0.66, "detune": 0.35},
        "code": """# Theremin Heterodyne Glide Synth (Field Synth)
param float glide = 0.48 [0.05, 1.0];
param float vibrato = 0.54 [0.0, 1.0];
param float warmth = 0.66 [0.1, 1.0];
param float detune = 0.35 [0.0, 1.0];

state float gf = 261.6;
state float p1 = 0; state float p2 = 0; state float lfo = 0;
state float env = 0; state float lp1 = 0; state float lp2 = 0;

slew = 0.00018 + 0.0012 * (1.0 - glide);
gf = gf + slew * (freq - gf);

lfo = (lfo + 5.6 / sr) % 1.0;
vib = sin(6.2831853 * lfo) * (0.008 * vibrato);
finst = gf * (1.0 + vib);

p1 = (p1 + finst / sr) % 1.0;
p2 = (p2 + (finst * (1.0015 + 0.003 * detune)) / sr) % 1.0;

if (gate > 0.5) { env = env + 0.0035 * (1.0 - env); } else { env = env * 0.9992; }

s1 = sin(6.2831853 * p1);
s2 = sin(6.2831853 * p2);
mixs = s1 * 0.68 + s2 * 0.32;

# Asymmetric triode tube warmth
tube = mixs + 0.24 * warmth * (mixs * mixs - 0.5);
lp1 = lp1 + 0.22 * (tube - lp1);
lp2 = lp2 + 0.14 * (lp1 - lp2);
sat = lp2 / (1.0 + abs(lp2 * 0.52));
out = clamp(sat * (0.14 + 0.86 * env) * 0.84, -0.92, 0.92);
""",
    },
]

# -------------------------------------------------------------
# 4. Field Effects Sources (domain: effect)
# -------------------------------------------------------------
FX_ITEMS = [
    {
        "slug": "lexicon-224-bloom-tank-fx",
        "title": "Lexicon 224 Bloom Tank FX",
        "description": "Lexicon 224 concert-hall tank processor with 4-stage allpass diffusion, pitch-wander delay modulation, high-frequency air damping, and 12-bit converter saturation.",
        "tags": ["lexicon", "reverb", "hall", "allpass", "diffusion", "vintage", "effect"],
        "params": {"decay": 0.64, "wander": 0.42, "damping": 0.56, "mix": 0.58},
        "code": """# Lexicon 224 Bloom Tank FX (Field Effect)
param float decay = 0.64 [0.1, 0.92];
param float wander = 0.42 [0.0, 1.0];
param float damping = 0.56 [0.1, 1.0];
param float mix = 0.58 [0.0, 1.0];

state float lfo = 0;
state float ap1 = 0; state float ap2 = 0; state float ap3 = 0; state float ap4 = 0;
state float lp = 0; state float fb = 0;

lfo = (lfo + 0.65 / sr) % 1.0;
modv = sin(6.2831853 * lfo) * 0.16 * wander;
g1 = clamp(0.54 + modv, -0.82, 0.82);
g2 = clamp(0.62 - modv * 0.8, -0.82, 0.82);

x = in + fb * (0.28 + 0.46 * decay);
y1 = -g1 * x + ap1; ap1 = x + g1 * y1;
y2 = -g2 * y1 + ap2; ap2 = y1 + g2 * y2;
y3 = -g1 * y2 + ap3; ap3 = y2 + g1 * y3;
y4 = -g2 * y3 + ap4; ap4 = y3 + g2 * y4;

lp = lp + clamp(0.12 + 0.52 * damping, 0.08, 0.72) * (y4 - lp);
fb = lp / (1.0 + abs(lp * 0.65));
out = clamp((in * (1.0 - mix * 0.45) + fb * mix) * 0.76, -0.92, 0.92);
""",
    },
    {
        "slug": "dimension-d-spatial-chorus-fx",
        "title": "Dimension D Spatial Chorus FX",
        "description": "Roland SDD-320 Dimension D style quadrature triangle-LFO spatial chorus with dual phase-shifted allpass combs, BBD mid warmth, and lush stereo width.",
        "tags": ["dimension-d", "chorus", "bbd", "spatial", "quadrature", "analog", "effect"],
        "params": {"depth": 0.58, "rate": 0.36, "warmth": 0.62, "mix": 0.64},
        "code": """# Dimension D Spatial Chorus FX (Field Effect)
param float depth = 0.58 [0.05, 1.0];
param float rate = 0.36 [0.05, 1.0];
param float warmth = 0.62 [0.1, 1.0];
param float mix = 0.64 [0.0, 1.0];

state float lfo1 = 0; state float lfo2 = 0.25;
state float ap1 = 0; state float ap2 = 0; state float ap3 = 0;
state float lp = 0;

inc = (0.25 + 1.25 * rate) / sr;
lfo1 = (lfo1 + inc) % 1.0;
lfo2 = (lfo2 + inc) % 1.0;

tri1 = 1.0 - 4.0 * abs(lfo1 - 0.5);
tri2 = 1.0 - 4.0 * abs(lfo2 - 0.5);

g1 = clamp(0.45 + 0.32 * depth * tri1, -0.84, 0.84);
g2 = clamp(0.45 + 0.32 * depth * tri2, -0.84, 0.84);

y1 = -g1 * in + ap1; ap1 = in + g1 * y1;
y2 = -g2 * y1 + ap2; ap2 = y1 + g2 * y2;
y3 = -g1 * y2 + ap3; ap3 = y2 + g1 * y3;

lp = lp + clamp(0.18 + 0.48 * warmth, 0.12, 0.78) * (y3 - lp);
wet = lp / (1.0 + abs(lp * 0.45));
out = clamp((in * (1.0 - mix * 0.42) + wet * mix) * 0.78, -0.92, 0.92);
""",
    },
]

# -------------------------------------------------------------
# 5. Field Pixel & WebGL Embed Sources (domain: pixel)
# -------------------------------------------------------------
PIXEL_ITEMS = [
    {
        "slug": "newtons-rings-lens-gap",
        "title": "Newtons Rings Lens Gap",
        "description": "Plano-convex optical glass lens resting on a quartz flat, rendering multi-wavelength RGB thin-film Newton's rings air-gap interference and specular rim highlights.",
        "embed_desc": "Audio-reactive WebGL thin-film optical interference of Newton's rings between a curved glass lens and flat quartz.",
        "tags": ["newtons-rings", "optics", "interference", "thin-film", "lens", "physics", "pixel"],
        "params": {"curvature": 16.0, "tilt": 0.28, "rim": 0.75},
        "code": """# Newtons Rings Lens Gap (Field Pixel)
param float curvature = 16.0 [6.0, 28.0];
param float tilt = 0.28 [0.0, 0.8];
param float rim = 0.75 [0.1, 1.0];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5) * 2.0;
c = vec2(sin(t * 0.32) * tilt * 0.25, cos(t * 0.27) * tilt * 0.20);
q = p - c;
r = length(p);
rq = length(q);

# Air-gap thickness d(r) ~ r^2 / (2R)
gap = rq * rq * curvature + 0.08 * sin(p.x * 4.5 + t * 0.4) * tilt;
# Multi-wavelength RGB optical phase (650nm, 532nm, 460nm)
wlen = vec3(1.0, 1.22, 1.41);
fringes = 0.5 + 0.5 * cos(gap * wlen * 6.2831853 + t * 0.6);

lensMask = smoothstep(0.92, 0.86, r);
rimGlow = exp(-abs(r - 0.86) * 28.0) * rim;

base = vec3(0.05, 0.06, 0.08);
spec = mix(vec3(0.24, 0.66, 0.62), vec3(0.79, 0.44, 0.57), fringes.r) * (0.45 + 0.55 * fringes.g);
spec = mix(spec, vec3(0.85, 0.75, 0.41), pow(fringes.b, 2.0) * 0.45);

rgb = mix(base, spec * (0.35 + 0.65 * lensMask), 0.85 * lensMask) + vec3(0.85, 0.90, 0.95) * rimGlow * 0.65;
col = clamp(rgb, 0.0, 1.0);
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
  vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5) * 2.0;
  vec2 c = vec2(sin(t * 0.32) * (0.08 + 0.12 * audio_bass), cos(t * 0.27) * 0.07);
  vec2 q = p - c;
  float r = length(p);
  float rq = length(q);

  float curv = 16.0 + audio_bass * 5.0;
  float gap = rq * rq * curv + 0.06 * sin(p.x * 4.5 + t * 0.4 + audio_mid * 2.0);
  vec3 wlen = vec3(1.0, 1.22, 1.41);
  vec3 fringes = 0.5 + 0.5 * cos(gap * wlen * 6.2831853 + t * 0.6 + audio_high * 1.5);

  float lensMask = smoothstep(0.92, 0.86, r);
  float rimGlow = exp(-abs(r - 0.86) * 28.0) * (0.75 + 0.25 * audio_high);

  vec3 base = vec3(0.05, 0.06, 0.08);
  vec3 spec = mix(vec3(0.24, 0.66, 0.62), vec3(0.79, 0.44, 0.57), fringes.r) * (0.45 + 0.55 * fringes.g);
  spec = mix(spec, vec3(0.85, 0.75, 0.41), pow(fringes.b, 2.0) * 0.45);

  vec3 rgb = mix(base, spec * (0.35 + 0.65 * lensMask), 0.85 * lensMask) + vec3(0.85, 0.90, 0.95) * rimGlow * 0.65;
  gl_FragColor = vec4(clamp(rgb, 0.0, 1.0), 1.0);
}""",
    },
    {
        "slug": "talbot-carpet-diffraction",
        "title": "Talbot Carpet Diffraction",
        "description": "Near-field Fresnel Talbot carpet self-imaging diffraction pattern behind a periodic Ronchi optical grating, rendered in deep indigo, cyan-slate, and warm gold.",
        "embed_desc": "Audio-reactive WebGL near-field Fresnel Talbot carpet diffraction lattice.",
        "tags": ["talbot", "diffraction", "fresnel", "optics", "grating", "interference", "pixel"],
        "params": {"grating": 10.0, "depth": 3.2, "contrast": 0.85},
        "code": """# Talbot Carpet Diffraction (Field Pixel)
param float grating = 10.0 [4.0, 20.0];
param float depth = 3.2 [1.0, 6.0];
param float contrast = 0.85 [0.2, 1.0];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5) * 2.0;
x = p.x * grating;
z = (p.y + 1.0) * depth + t * 0.35;

# Sum first 4 spatial harmonics with quadratic Talbot phase k^2 * z
re = 0.5 + 0.45 * cos(x) * cos(z) + 0.28 * cos(2.0 * x) * cos(4.0 * z) + 0.18 * cos(3.0 * x) * cos(9.0 * z) + 0.12 * cos(4.0 * x) * cos(16.0 * z);
im = -0.45 * cos(x) * sin(z) - 0.28 * cos(2.0 * x) * sin(4.0 * z) - 0.18 * cos(3.0 * x) * sin(9.0 * z) - 0.12 * cos(4.0 * x) * sin(16.0 * z);

amp = clamp((re * re + im * im) * 0.72 * contrast, 0.0, 1.0);
indigo = vec3(0.055, 0.085, 0.145);
cyan = vec3(0.282, 0.710, 0.769);
gold = vec3(0.925, 0.790, 0.460);

rgb = mix(indigo, cyan, smoothstep(0.08, 0.55, amp));
rgb = mix(rgb, gold, smoothstep(0.52, 0.92, amp));
col = clamp(rgb, 0.0, 1.0);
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
  vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5) * 2.0;
  float x = p.x * (10.0 + audio_bass * 3.0);
  float z = (p.y + 1.0) * (3.2 + audio_mid * 0.9) + t * 0.35;

  float re = 0.5;
  float im = 0.0;
  re += 0.45 * cos(x) * cos(z);
  im -= 0.45 * cos(x) * sin(z);
  re += 0.25 * cos(2.0 * x) * cos(4.0 * z);
  im -= 0.25 * cos(2.0 * x) * sin(4.0 * z);
  re += 0.16 * cos(3.0 * x) * cos(9.0 * z);
  im -= 0.16 * cos(3.0 * x) * sin(9.0 * z);
  re += 0.10 * cos(4.0 * x) * cos(16.0 * z);
  im -= 0.10 * cos(4.0 * x) * sin(16.0 * z);

  float amp = clamp((re * re + im * im) * (0.68 + 0.22 * audio_high), 0.0, 1.0);
  vec3 indigo = vec3(0.043, 0.063, 0.106);
  vec3 cyan = vec3(0.282, 0.710, 0.769);
  vec3 gold = vec3(0.902, 0.780, 0.459);

  vec3 rgb = mix(indigo, cyan, smoothstep(0.12, 0.65, amp));
  rgb = mix(rgb, gold, smoothstep(0.62, 0.96, amp));
  gl_FragColor = vec4(clamp(rgb, 0.0, 1.0), 1.0);
}""",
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

    print("\n=== PACK 70 GATE REPORT ===")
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
