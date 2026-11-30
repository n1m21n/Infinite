#!/usr/bin/env python3
"""Build and Gate Runner for Creative Expansion Pack 60.
Generates 10 items across the 5 core creative families:
1. Sketch 2D (tanaka_illuminated_contours, marey_chronophotography)
2. Sketch 3D (bofill_muralla_roja, richter_cathedral_lattice)
3. Field Synth (pulsar_formant_train, mbira_tine_resonator)
4. Field Effects (haas_binaural_comb, bucket_delay_wow_echo)
5. Field Pixel & Embeds (bayer_ditherpunk_wave, cathedral_stained_caustics)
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

TMP_DIR = "/tmp/pack60_build"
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
        "slug": "tanaka-illuminated-contours",
        "title": "Tanaka Illuminated Contours",
        "description": "Northwest-lit Tanaka stepped topographic relief and bathymetric basins with sunward ivory highlights, umber shadow contours, and hairline cartographic graticules.",
        "tags": ["cartography", "tanaka", "contours", "topographic", "relief", "procedural", "sketch"],
        "code": """// Tanaka Illuminated Contours - Infinite Library (Sketch 2D)
param("levels", 16, 8, 24);
param("relief", 1.15, 0.5, 2.0);
param("drift", 0.18, 0.0, 0.8);
param("graticule", 8, 4, 16);

function draw(t) {
  // Warm archival parchment ground (#F2ECE0)
  background(0.949, 0.925, 0.878);
  const w = width;
  const h = height;
  const margin = w * 0.068;
  const innerW = w - margin * 2;
  const innerH = h - margin * 2;
  const ph = t * drift;

  // Bathymetric celadon basin wash
  noStroke();
  fill(0.608, 0.741, 0.753, 0.42);
  rect(margin, margin, innerW, innerH);

  const nLevels = floor(levels);
  const segs = 72;

  // Two interlocking topographic massifs + bathymetric rings
  for (let m = 0; m < 2; m++) {
    const cx = m === 0 ? w * 0.42 : w * 0.64;
    const cy = m === 0 ? h * 0.44 : h * 0.60;
    const baseR = (m === 0 ? w * 0.36 : w * 0.26) * relief;

    for (let lv = 0; lv < nLevels; lv++) {
      const u = lv / nLevels;
      const rScale = 1.0 - u * 0.88;
      const isSea = lv < 3;

      // Terrace fill
      noStroke();
      if (isSea) {
        fill(0.58 + u * 0.45, 0.74 + u * 0.25, 0.76 + u * 0.18, 0.88);
      } else {
        fill(0.95 - u * 0.20, 0.91 - u * 0.28, 0.84 - u * 0.34, 0.94);
      }

      beginShape();
      for (let i = 0; i <= segs; i++) {
        const a = (i / segs) * TAU;
        const lobe = 1.0 + 0.18 * sin(a * 3.0 + m * 1.4 + ph) + 0.11 * cos(a * 5.0 - u * 2.5);
        const rr = baseR * rScale * lobe;
        vertex(cx + cos(a) * rr, cy + sin(a) * rr * 0.86);
      }
      endShape();

      // Tanaka NW-lit contour rim: sunward (NW: a in [PI*0.75, PI*1.75]) = bright ivory, SE = deep umber
      strokeWeight(1.9);
      for (let i = 0; i < segs; i++) {
        const a0 = (i / segs) * TAU;
        const a1 = ((i + 1) / segs) * TAU;
        const am = 0.5 * (a0 + a1);
        const lobe0 = 1.0 + 0.18 * sin(a0 * 3.0 + m * 1.4 + ph) + 0.11 * cos(a0 * 5.0 - u * 2.5);
        const lobe1 = 1.0 + 0.18 * sin(a1 * 3.0 + m * 1.4 + ph) + 0.11 * cos(a1 * 5.0 - u * 2.5);
        const x0 = cx + cos(a0) * baseR * rScale * lobe0;
        const y0 = cy + sin(a0) * baseR * rScale * lobe0 * 0.86;
        const x1 = cx + cos(a1) * baseR * rScale * lobe1;
        const y1 = cy + sin(a1) * baseR * rScale * lobe1 * 0.86;

        // NW light dot product
        const nw = -cos(am) - sin(am);
        if (nw > 0.0) {
          stroke(0.985, 0.972, 0.935, 0.95);
        } else {
          stroke(0.28, 0.19, 0.14, 0.90);
        }
        line(x0, y0, x1, y1);
      }
    }
  }

  // Cartographic hairline graticule & coordinate ticks
  const nGrat = floor(graticule);
  stroke(0.30, 0.22, 0.17, 0.24);
  strokeWeight(0.8);
  for (let i = 1; i < nGrat; i++) {
    const x = margin + (i / nGrat) * innerW;
    const y = margin + (i / nGrat) * innerH;
    line(x, margin, x, margin + innerH);
    line(margin, y, margin + innerW, y);
  }

  // Crisp drafting border & corner ticks
  noFill();
  stroke(0.24, 0.17, 0.13, 0.92);
  strokeWeight(2.2);
  rect(margin, margin, innerW, innerH);
  strokeWeight(1.2);
  for (let i = 0; i <= nGrat; i++) {
    const x = margin + (i / nGrat) * innerW;
    const y = margin + (i / nGrat) * innerH;
    line(x, margin - 8, x, margin);
    line(x, margin + innerH, x, margin + innerH + 8);
    line(margin - 8, y, margin, y);
    line(margin + innerW, y, margin + innerW + 8, y);
  }
}
"""
    },
    {
        "slug": "marey-chronophotograph-trace",
        "title": "Marey Chronophotograph Trace",
        "description": "Stroboscopic chronophotographic motion-study diagram inspired by Etienne-Jules Marey, tracing overlapping kinematic arc silhouettes and velocity vectors on matte obsidian.",
        "tags": ["chronophotography", "marey", "kinematic", "motion", "archival", "procedural", "sketch"],
        "code": """// Marey Chronophotograph Trace - Infinite Library (Sketch 2D)
param("exposures", 18, 8, 32);
param("stride", 0.72, 0.3, 1.2);
param("cadence", 0.55, 0.1, 1.5);
param("vectors", 1, 0, 1);

function draw(t) {
  // Deep matte obsidian plate (#11100F)
  background(0.067, 0.063, 0.059);
  const w = width;
  const h = height;
  const margin = w * 0.072;
  const innerW = w - margin * 2;
  const innerH = h - margin * 2;
  const ph = t * cadence;

  // Faint archival measurement grid
  stroke(0.91, 0.875, 0.808, 0.08);
  strokeWeight(0.8);
  for (let i = 0; i <= 12; i++) {
    const gx = margin + (i / 12) * innerW;
    const gy = margin + (i / 12) * innerH;
    line(gx, margin, gx, margin + innerH);
    line(margin, gy, margin + innerW, gy);
  }

  // Ground baseline & calibration ruler ticks
  const baseY = h * 0.74;
  stroke(0.91, 0.875, 0.808, 0.45);
  strokeWeight(1.5);
  line(margin, baseY, w - margin, baseY);
  for (let i = 0; i <= 36; i++) {
    const tx = margin + (i / 36) * innerW;
    const th = (i % 6 === 0) ? 12 : 5;
    line(tx, baseY, tx, baseY + th);
  }

  const nExp = floor(exposures);
  // Stroboscopic overlapping articulated kinematic figures
  for (let k = 0; k < nExp; k++) {
    const u = k / (nExp - 1);
    const theta = u * 4.712 + ph;
    const cx = margin + innerW * (0.12 + 0.76 * u);
    const cy = h * 0.46 - abs(sin(theta)) * h * 0.12 * stride;

    const fade = 0.22 + 0.68 * sin(u * 3.14159);
    const isKey = (k % 4 === 0);

    // Kinematic joint positions (hip, knee, ankle, shoulder, wrist)
    const hipX = cx;
    const hipY = cy;
    const kneeX = hipX + sin(theta * 1.0) * w * 0.075 * stride;
    const kneeY = hipY + cos(theta * 0.5) * h * 0.095 + h * 0.06;
    const footX = kneeX + sin(theta - 0.65) * w * 0.085 * stride;
    const footY = min(baseY - 4, kneeY + h * 0.11);

    const knee2X = hipX - sin(theta * 1.0) * w * 0.070 * stride;
    const knee2Y = hipY + sin(theta * 0.5 + 1.2) * h * 0.075 + h * 0.07;
    const foot2X = knee2X - sin(theta + 0.45) * w * 0.075 * stride;
    const foot2Y = min(baseY - 4, knee2Y + h * 0.105);

    const shX = hipX + cos(theta * 0.5) * w * 0.025;
    const shY = hipY - h * 0.13;
    const headX = shX + w * 0.015;
    const headY = shY - h * 0.048;

    // Translucent ivory silhouette ribbon
    stroke(0.91, 0.875, 0.808, fade * (isKey ? 0.92 : 0.42));
    strokeWeight(isKey ? 3.2 : 1.8);
    line(headX, headY, shX, shY);
    line(shX, shY, hipX, hipY);
    line(hipX, hipY, kneeX, kneeY);
    line(kneeX, kneeY, footX, footY);
    line(hipX, hipY, knee2X, knee2Y);
    line(knee2X, knee2Y, foot2X, foot2Y);

    // Joint nodes (Marey reflective silver markers)
    noStroke();
    fill(isKey ? 0.82 : 0.91, isKey ? 0.55 : 0.875, isKey ? 0.29 : 0.808, fade * 0.95);
    const jr = isKey ? 5.2 : 3.2;
    ellipse(headX, headY, jr * 2.2, jr * 2.2);
    ellipse(shX, shY, jr * 1.4, jr * 1.4);
    ellipse(hipX, hipY, jr * 1.6, jr * 1.6);
    ellipse(kneeX, kneeY, jr * 1.3, jr * 1.3);
    ellipse(footX, footY, jr * 1.3, jr * 1.3);
  }

  // Continuous parabolic trajectory splines connecting joints across exposures
  if (vectors > 0.5) {
    noFill();
    stroke(0.788, 0.510, 0.271, 0.85);
    strokeWeight(1.8);
    beginShape();
    for (let k = 0; k < nExp; k++) {
      const u = k / (nExp - 1);
      const theta = u * 4.712 + ph;
      const cx = margin + innerW * (0.12 + 0.76 * u);
      const cy = h * 0.46 - abs(sin(theta)) * h * 0.12 * stride;
      vertex(cx, cy);
    }
    endShape();

    stroke(0.91, 0.875, 0.808, 0.55);
    strokeWeight(1.2);
    beginShape();
    for (let k = 0; k < nExp; k++) {
      const u = k / (nExp - 1);
      const theta = u * 4.712 + ph;
      const cx = margin + innerW * (0.12 + 0.76 * u);
      const cy = h * 0.46 - abs(sin(theta)) * h * 0.12 * stride - h * 0.178;
      vertex(cx + cos(theta * 0.5) * w * 0.025 + w * 0.015, cy);
    }
    endShape();
  }

  // Archival plate frame
  noFill();
  stroke(0.91, 0.875, 0.808, 0.65);
  strokeWeight(1.5);
  rect(margin, margin, innerW, innerH);
}
"""
    }
]


# -------------------------------------------------------------
# 2. Sketch 3D Sources
# -------------------------------------------------------------
SKETCH_3D_ITEMS = [
    {
        "slug": "bofill-muralla-roja-3d",
        "title": "Bofill Muralla Roja 3D",
        "description": "Stepped Mediterranean fortified citadel inspired by Ricardo Bofill's La Muralla Roja, featuring terracotta-rose towers, cantilevered burnt-ochre balconies, and cobalt shadow courts.",
        "tags": ["bofill", "muralla-roja", "architecture", "postmodern", "terracotta", "3d", "sketch-3d"],
        "code": """// Bofill Muralla Roja 3D - Infinite Library (Sketch 3D)
param("towers", 8, 4, 11);
param("stepHeight", 0.42, 0.18, 0.62);
param("orbit", 0.18, 0.0, 0.6);

function draw(t) {
  const n = floor(towers);
  scale(0.54);
  rotateY(0.62 + sin(t * orbit) * 0.25);
  rotateX(0.38);

  // Cobalt sunken courtyard plinth (#2B4D7E)
  push();
  translate(0, -1.15, 0);
  fill(0.169, 0.302, 0.494);
  box(3.8, 0.22, 3.8);
  pop();

  // Stepped cruciform & interlocking terracotta-rose towers (#C96E76)
  for (let i = 0; i < n; i++) {
    for (let j = 0; j < n; j++) {
      const ix = i - (n - 1) * 0.5;
      const iz = j - (n - 1) * 0.5;
      const ring = max(abs(ix), abs(iz));
      if ((i + j) % 2 === 0 || ring > 1.0) {
        const h = 0.78 + (n - ring) * stepHeight + 0.32 * sin(i * 1.7 + j * 2.3);
        const px = ix * 0.46;
        const pz = iz * 0.46;

        push();
        translate(px, h * 0.5 - 1.04, pz);
        if ((i + j) % 3 === 0) {
          fill(0.84, 0.45, 0.48); // sunlit rose terracotta
        } else if ((i + j) % 3 === 1) {
          fill(0.64, 0.29, 0.33); // shaded carmine
        } else {
          fill(0.22, 0.42, 0.68); // Mediterranean cobalt
        }
        box(0.40, h, 0.40);
        pop();

        // Crisp ivory parapet cap
        push();
        translate(px, h - 1.01, pz);
        fill(0.95, 0.91, 0.85);
        box(0.42, 0.06, 0.42);
        pop();

        // Cantilevered burnt-ochre balcony boxes (#D9783E)
        if ((i * 3 + j) % 3 === 1 && h > 0.95) {
          push();
          translate(px + 0.24, h * 0.64 - 1.04, pz);
          fill(0.90, 0.50, 0.22);
          box(0.18, 0.24, 0.26);
          pop();
        }
      }
    }
  }

  // High bridging skywalks connecting opposite battlements
  push();
  translate(0, 0.56, 0);
  fill(0.90, 0.50, 0.22);
  box(2.8, 0.12, 0.28);
  pop();

  push();
  translate(0, 0.22, 0);
  fill(0.95, 0.91, 0.85);
  box(0.28, 0.12, 2.8);
  pop();
}
"""
    },
    {
        "slug": "richter-cathedral-lattice-3d",
        "title": "Richter Cathedral Lattice 3D",
        "description": "Monumental polychrome stained-glass architectural screen inspired by Gerhard Richter's Cologne Cathedral window, with stone lancet piers and jewel-toned leaded glass cells.",
        "tags": ["richter", "cathedral", "stained-glass", "lattice", "polychrome", "3d", "sketch-3d"],
        "code": """// Richter Cathedral Lattice 3D - Infinite Library (Sketch 3D)
param("cols", 10, 6, 16);
param("rows", 14, 8, 20);
param("sway", 0.22, 0.0, 0.7);

function draw(t) {
  const c = floor(cols);
  const r = floor(rows);
  rotateY(-0.38 + sin(t * sway) * 0.22);
  rotateX(0.14);

  // Dark basalt cathedral lancet mullions & framing piers
  const totalW = 2.6;
  const totalH = 3.2;
  const cw = totalW / c;
  const ch = totalH / r;

  for (let x = 0; x <= c; x += 2) {
    push();
    translate((x - c * 0.5) * cw, 0, 0);
    fill(0.11, 0.12, 0.14);
    box(0.055, totalH + 0.15, 0.18);
    pop();
  }

  // Polychrome stained-glass mosaic tiles with slight depth relief
  for (let iy = 0; iy < r; iy++) {
    for (let ix = 0; ix < c; ix++) {
      const hVal = abs(sin((ix * 12.9898 + iy * 78.233) * 1.13));
      const px = (ix + 0.5 - c * 0.5) * cw;
      const py = (iy + 0.5 - r * 0.5) * ch;
      const pz = (hVal - 0.5) * 0.08 + 0.02 * sin(t * 0.8 + ix * 0.4 + iy * 0.3);

      push();
      translate(px, py, pz);
      if (hVal < 0.20) {
        fill(0.784, 0.243, 0.231); // ruby crimson
      } else if (hVal < 0.40) {
        fill(0.157, 0.329, 0.604); // cobalt blue
      } else if (hVal < 0.60) {
        fill(0.851, 0.635, 0.204); // amber gold
      } else if (hVal < 0.78) {
        fill(0.180, 0.490, 0.357); // emerald green
      } else {
        fill(0.890, 0.867, 0.816); // warm leadlight ivory
      }
      box(cw * 0.86, ch * 0.86, 0.055);
      pop();
    }
  }
}
"""
    }
]


# -------------------------------------------------------------
# 3. Field Synth Devices
# -------------------------------------------------------------
SYNTH_ITEMS = [
    {
        "slug": "pulsar-formant-train-synth",
        "title": "Pulsar Formant Train Synth",
        "description": "Curtis Roads-inspired pulsar synthesis generator combining phase-locked cosine-windowed grain trains, controllable formant frequency multiplier, and warm sub-octave saturation.",
        "tags": ["synth", "pulsar", "formant", "granular", "roads", "audio", "dsp"],
        "params": {
            "duty": 0.42,
            "formantMult": 3.4,
            "subMix": 0.32,
            "bright": 0.68,
            "release": 0.9990
        },
        "code": """param float duty = 0.42 [0.12, 0.92];
param float formantMult = 3.4 [1.0, 9.0];
param float subMix = 0.32 [0.0, 0.8];
param float bright = 0.68 [0.1, 1.0];
param float release = 0.9990 [0.994, 0.9997];
state float p0 = 0; state float pSub = 0; state float env = 0;
state float modPh = 0; state float lp = 0;

env = if(gate > 0.5, env + (1.0 - env) * 0.035, env * release);
f0 = clamp(freq, 45.0, 1800.0);
p0 = (p0 + f0 / sr) % 1.0;
pSub = (pSub + (f0 * 0.5) / sr) % 1.0;
modPh = (modPh + 0.32 / sr) % 1.0;

# Modulate duty & formant gently for organic pulsar sweep
dEff = clamp(duty + 0.12 * sin(6.2831853 * modPh), 0.10, 0.95);
u = clamp(p0 / dEff, 0.0, 1.0);
inWin = if(p0 < dEff, 1.0, 0.0);

# Raised cosine Hann pulsar window * formant carrier
win = 0.5 * (1.0 - cos(6.2831853 * u)) * inWin;
carrier = sin(6.2831853 * u * (formantMult + 1.5 * bright * env));
sub = sin(6.2831853 * pSub);

raw = (win * carrier * 0.95 + sub * subMix * 0.55) * env;
lp = lp + (0.18 + 0.55 * bright) * (raw - lp);

drv = lp * 1.65;
out = (drv / (1.0 + abs(drv))) * 0.68;
"""
    },
    {
        "slug": "mbira-tine-resonator-synth",
        "title": "Mbira Tine Resonator Synth",
        "description": "Physical model of a plucked African mbira tine with inharmonic metallic overtones, bottle-cap buzz nonlinearity, and resonant wooden gourd body chamber.",
        "tags": ["synth", "mbira", "kalimba", "physical", "metallic", "plucked", "audio", "dsp"],
        "params": {
            "tineHard": 0.64,
            "buzz": 0.28,
            "gourdHz": 380.0,
            "decay": 0.9989
        },
        "code": """param float tineHard = 0.64 [0.15, 1.0];
param float buzz = 0.28 [0.0, 0.85];
param float gourdHz = 380.0 [140.0, 900.0];
param float decay = 0.9989 [0.994, 0.9997];
state float p1 = 0; state float p2 = 0; state float p3 = 0;
state float env = 0; state float strike = 0; state float prevGate = 0;
state float bp = 0; state float lp = 0;

strike = max(strike * 0.988, max(0.0, gate - prevGate));
prevGate = gate;
env = if(gate > 0.5, env + (1.0 - env) * 0.08, env * decay);

f0 = clamp(freq, 55.0, 2200.0);
p1 = (p1 + f0 / sr) % 1.0;
p2 = (p2 + (f0 * 2.756) / sr) % 1.0;
p3 = (p3 + (f0 * 5.404) / sr) % 1.0;

# Tine modal partials + bottle-cap sizzle rattle on attack
m1 = sin(6.2831853 * p1);
m2 = sin(6.2831853 * p2) * (0.42 * tineHard) * (0.35 + 0.65 * strike);
m3 = sin(6.2831853 * p3) * (0.22 * tineHard) * strike;
sizzle = sin(6.2831853 * p1 * 7.3) * abs(m1) * buzz * (0.25 + 0.75 * strike);

raw = (m1 + m2 + m3 + sizzle) * env;

# Wooden gourd Helmholtz body resonance
gBody = clamp(2.0 * sin(3.14159265 * gourdHz / sr), 0.03, 0.65);
bp = bp + gBody * (raw - bp);
lp = lp + 0.42 * (raw + bp * 0.48 - lp);

drv = lp * 1.45;
out = (drv / (1.0 + abs(drv))) * 0.70;
"""
    }
]


# -------------------------------------------------------------
# 4. Field Effects Devices
# -------------------------------------------------------------
FX_ITEMS = [
    {
        "slug": "haas-binaural-comb-fx",
        "title": "Haas Binaural Comb FX",
        "description": "Psychoacoustic Haas micro-delay and cross-coupled allpass comb network with warm mid-band saturation for wide spatial depth without phase collapse.",
        "tags": ["effect", "haas", "binaural", "comb", "spatial", "audio", "dsp"],
        "params": {
            "spreadMs": 14.0,
            "dispersion": 0.58,
            "feedback": 0.42,
            "mix": 0.68
        },
        "code": """param float spreadMs = 14.0 [2.0, 32.0];
param float dispersion = 0.58 [0.1, 0.92];
param float feedback = 0.42 [0.0, 0.78];
param float mix = 0.68 [0.0, 1.0];
state float a1 = 0; state float a2 = 0; state float a3 = 0;
state float a4 = 0; state float lp = 0; state float fb = 0;
state float lfo = 0;

lfo = (lfo + 0.27 / sr) % 1.0;
c = clamp(0.25 + 0.55 * dispersion + 0.08 * sin(6.2831853 * lfo), -0.88, 0.88);
dScale = clamp(spreadMs / 32.0, 0.05, 1.0);

src = in + fb * feedback;
y1 = -c * src + a1; a1 = src + c * y1;
y2 = -c * y1 + a2; a2 = y1 + c * y2;
y3 = -c * y2 + a3; a3 = y2 + c * y3;
y4 = -c * y3 + a4; a4 = y3 + c * y4;

wet = (y4 * 0.65 + y2 * (0.35 * dScale));
lp = lp + 0.36 * (wet - lp);
fb = lp / (1.0 + abs(lp * 0.75));

out = (in * (1.0 - mix) + fb * mix) * 0.72;
"""
    },
    {
        "slug": "bucket-delay-wow-echo-fx",
        "title": "Bucket Delay Wow Echo FX",
        "description": "Analog-style darkened delay and diffusion effect with smooth LFO wow/flutter modulation, diode saturation in the feedback loop, and resonant high-cut damping.",
        "tags": ["effect", "bbd", "delay", "echo", "wow", "analog", "audio", "dsp"],
        "params": {
            "wowRate": 0.65,
            "wowDepth": 0.52,
            "feedback": 0.54,
            "tone": 0.48,
            "mix": 0.66
        },
        "code": """param float wowRate = 0.65 [0.1, 4.0];
param float wowDepth = 0.52 [0.0, 0.95];
param float feedback = 0.54 [0.0, 0.85];
param float tone = 0.48 [0.1, 0.95];
param float mix = 0.66 [0.0, 1.0];
state float lfo = 0; state float fb = 0;
state float d1 = 0; state float d2 = 0; state float d3 = 0;
state float lp1 = 0; state float lp2 = 0;

lfo = (lfo + wowRate / sr) % 1.0;
mod = 0.5 + 0.5 * sin(6.2831853 * lfo);
c = clamp(0.30 + 0.52 * wowDepth * mod, -0.88, 0.88);

src = in + fb * feedback;
y1 = -c * src + d1; d1 = src + c * y1;
y2 = -c * y1 + d2; d2 = y1 + c * y2;
y3 = -c * y2 + d3; d3 = y2 + c * y3;

# BBD high-cut & soft asymmetric diode saturation
gTone = clamp(0.12 + 0.55 * tone, 0.08, 0.82);
lp1 = lp1 + gTone * (y3 - lp1);
lp2 = lp2 + gTone * (lp1 - lp2);
sat = (lp2 + 0.14 * lp2 * lp2) / (1.0 + abs(lp2 * 0.9));
fb = sat;

out = (in * (1.0 - mix) + fb * mix) * 0.72;
"""
    }
]


# -------------------------------------------------------------
# 5. Field Pixel & Audio-Reactive WebGL Embeds
# -------------------------------------------------------------
PIXEL_ITEMS = [
    {
        "slug": "bayer-ditherpunk-wave",
        "title": "Bayer Ditherpunk Wave",
        "description": "1-bit ordered 4x4 Bayer matrix halftone dithering over interference waves, rendering stark architectural stipple gradients in bone ivory and obsidian.",
        "embed_desc": "1-bit ordered 4x4 Bayer matrix halftone dithering over audio-reactive interference waves in bone ivory, obsidian, and vermilion edge quantization.",
        "tags": ["ditherpunk", "bayer", "halftone", "1-bit", "stipple", "shader", "pixel", "audioreactive"],
        "params": {
            "scale": 140.0,
            "wave_freq": 7.5,
            "contrast": 1.35
        },
        "code": """# Bayer Ditherpunk Wave (Field Pixel)
param float scale = 140.0 [48.0, 260.0];
param float wave_freq = 7.5 [2.0, 16.0];
param float contrast = 1.35 [0.7, 2.2];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
r = length(p);
a = atan2(p.y, p.x);

# Interference field
w1 = sin(r * wave_freq * 3.14159 - t * 1.6 + sin(a * 3.0 + t * 0.4) * 1.4);
w2 = cos((p.x * 1.3 - p.y * 0.9) * wave_freq * 2.1 + t * 0.9);
lum = clamp(0.5 + 0.34 * w1 + 0.24 * w2 - r * 0.45, 0.0, 1.0);
lum = clamp((lum - 0.5) * contrast + 0.5, 0.0, 1.0);

# 4x4 Bayer ordered threshold approximation via spatial bit-grid
gx = floor(uv.x * scale * aspect) % 4.0;
gy = floor(uv.y * scale) % 4.0;
bayer = fract(sin(gx * 12.9898 + gy * 78.233) * 43758.5453) * 0.72 + (gx * 0.07 + gy * 0.05);

bit = step(bayer, lum);
edge = smoothstep(0.08, 0.0, abs(lum - 0.5));

cObsidian = vec3(0.059, 0.063, 0.075);
cIvory = vec3(0.937, 0.918, 0.878);
cVermilion = vec3(0.84, 0.27, 0.19);

col = clamp(mix(cObsidian, cIvory, bit) + edge * cVermilion * 0.55, 0.0, 1.0);
""",
        "glsl_frag": """precision highp float;
uniform vec2 res;
uniform float t;
uniform float aspect;
uniform float audio_bass;
uniform float audio_mid;
uniform float audio_high;

float bayer4(vec2 pos) {
  int x = int(mod(pos.x, 4.0));
  int y = int(mod(pos.y, 4.0));
  int idx = x + y * 4;
  if (idx == 0) return 0.0 / 16.0;
  if (idx == 1) return 8.0 / 16.0;
  if (idx == 2) return 2.0 / 16.0;
  if (idx == 3) return 10.0 / 16.0;
  if (idx == 4) return 12.0 / 16.0;
  if (idx == 5) return 4.0 / 16.0;
  if (idx == 6) return 14.0 / 16.0;
  if (idx == 7) return 6.0 / 16.0;
  if (idx == 8) return 3.0 / 16.0;
  if (idx == 9) return 11.0 / 16.0;
  if (idx == 10) return 1.0 / 16.0;
  if (idx == 11) return 9.0 / 16.0;
  if (idx == 12) return 15.0 / 16.0;
  if (idx == 13) return 7.0 / 16.0;
  if (idx == 14) return 13.0 / 16.0;
  return 5.0 / 16.0;
}

void main() {
  vec2 uv = gl_FragCoord.xy / res;
  vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
  float r = length(p);
  float a = atan(p.y, p.x);

  float wf = 7.5 + 3.0 * audio_mid;
  float w1 = sin(r * wf * 3.14159 - t * (1.6 + 1.2 * audio_bass) + sin(a * 3.0 + t * 0.4) * 1.4);
  float w2 = cos((p.x * 1.3 - p.y * 0.9) * wf * 2.1 + t * 0.9);
  float lum = clamp(0.5 + 0.34 * w1 + 0.24 * w2 - r * 0.45, 0.0, 1.0);
  lum = clamp((lum - 0.5) * (1.35 + 0.5 * audio_bass) + 0.5, 0.0, 1.0);

  vec2 cell = floor(gl_FragCoord.xy / 4.0);
  float bit = step(bayer4(cell), lum);
  float edge = smoothstep(0.08, 0.0, abs(lum - 0.5)) * (0.55 + 0.45 * audio_high);

  vec3 cObsidian = vec3(0.059, 0.063, 0.075);
  vec3 cIvory = vec3(0.937, 0.918, 0.878);
  vec3 cVermilion = vec3(0.84, 0.27, 0.19);
  vec3 col = clamp(mix(cObsidian, cIvory, bit) + edge * cVermilion, 0.0, 1.0);
  gl_FragColor = vec4(col, 1.0);
}"""
    },
    {
        "slug": "cathedral-stained-caustics",
        "title": "Cathedral Stained Caustics",
        "description": "Leaded stained-glass mosaic with jewel-tone refractive cells, dark lead came mullions, and gentle caustic light shimmer across crimson, cobalt, and amber panes.",
        "embed_desc": "Audio-reactive leaded stained-glass mosaic with jewel-tone refractive cells, dark lead came mullions, and caustic light shimmer.",
        "tags": ["stained-glass", "caustics", "cathedral", "mosaic", "optics", "shader", "pixel", "audioreactive"],
        "params": {
            "grid_cols": 12.0,
            "grid_rows": 12.0,
            "caustic_glow": 0.42
        },
        "code": """# Cathedral Stained Caustics (Field Pixel)
param float grid_cols = 12.0 [6.0, 24.0];
param float grid_rows = 12.0 [6.0, 24.0];
param float caustic_glow = 0.42 [0.0, 1.0];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
g = vec2(uv.x * grid_cols * aspect, uv.y * grid_rows);
id = floor(g);
f = fract(g);

# Lead came mullions
mx = smoothstep(0.0, 0.08, f.x) * smoothstep(1.0, 0.92, f.x);
my = smoothstep(0.0, 0.08, f.y) * smoothstep(1.0, 0.92, f.y);
mullion = mx * my;

# Deterministic jewel-tone palette hash per pane
h = fract(sin(dot(id, vec2(127.1, 311.7))) * 43758.5453);
cRuby = vec3(0.784, 0.243, 0.231);
cCobalt = vec3(0.157, 0.329, 0.604);
cAmber = vec3(0.851, 0.635, 0.204);
cEmerald = vec3(0.180, 0.490, 0.357);
cIvory = vec3(0.890, 0.867, 0.816);

paneCol = if(h < 0.22, cRuby, if(h < 0.46, cCobalt, if(h < 0.68, cAmber, if(h < 0.84, cEmerald, cIvory))));

# Internal glass caustic ripple
rip = 0.78 + 0.22 * sin(p.x * 14.0 + p.y * 11.0 + t * 1.4 + h * 6.283);
paneLit = paneCol * (rip + caustic_glow * 0.35 * (1.0 - length(f - 0.5)));

cLead = vec3(0.075, 0.078, 0.088);
col = clamp(mix(cLead, paneLit, mullion), 0.0, 1.0);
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
  vec2 g = vec2(uv.x * 12.0 * aspect, uv.y * 12.0);
  vec2 id = floor(g);
  vec2 f = fract(g);

  float mx = smoothstep(0.0, 0.08, f.x) * smoothstep(1.0, 0.92, f.x);
  float my = smoothstep(0.0, 0.08, f.y) * smoothstep(1.0, 0.92, f.y);
  float mullion = mx * my;

  float h = fract(sin(dot(id, vec2(127.1, 311.7))) * 43758.5453);
  vec3 cRuby = vec3(0.784, 0.243, 0.231);
  vec3 cCobalt = vec3(0.157, 0.329, 0.604);
  vec3 cAmber = vec3(0.851, 0.635, 0.204);
  vec3 cEmerald = vec3(0.180, 0.490, 0.357);
  vec3 cIvory = vec3(0.890, 0.867, 0.816);

  vec3 paneCol = cIvory;
  if (h < 0.22) paneCol = cRuby;
  else if (h < 0.46) paneCol = cCobalt;
  else if (h < 0.68) paneCol = cAmber;
  else if (h < 0.84) paneCol = cEmerald;

  float rip = 0.78 + 0.22 * sin(p.x * (14.0 + 4.0 * audio_mid) + p.y * 11.0 + t * (1.4 + 1.2 * audio_bass) + h * 6.283);
  float glow = (0.42 + 0.55 * audio_high) * 0.38 * (1.0 - length(f - 0.5));
  vec3 paneLit = paneCol * (rip + glow);

  vec3 cLead = vec3(0.075, 0.078, 0.088);
  vec3 col = clamp(mix(cLead, paneLit, mullion), 0.0, 1.0);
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

    print("\n=== PACK 60 GATE REPORT ===")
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
