#!/usr/bin/env python3
"""Build and Gate Runner for Creative Expansion Pack 73.
Generates 10 items across the 5 core creative families:
1. Sketch 2D (lissitzky-proun-construct, penrose-kite-dart)
2. Sketch 3D (nervi-ferrocement-vault-3d, frei-otto-tensile-net-3d)
3. Field Synth (buchla-easel-wavefold-synth, casio-cz-phase-dist-synth)
4. Field Effects (barberpole-dispersion-fx, solari-relay-clockwork-fx)
5. Field Pixel & Embeds (lichtenberg-corona-discharge, rayleigh-benard-convection)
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

TMP_DIR = "/tmp/pack73_build"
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
        "slug": "lissitzky-proun-construct",
        "title": "Lissitzky Proun Construct",
        "description": "Constructivist Proun axonometric study with oxblood planetary arcs, floating charcoal-slate prisms, vermilion diagonal tension bars, and drafting crosshairs.",
        "tags": ["constructivism", "proun", "lissitzky", "axonometric", "geometric", "sketch"],
        "code": """// Lissitzky Proun Construct - Infinite Library (Sketch 2D)
param("tilt", 0.42, 0.15, 0.75);
param("beams", 7, 4, 11);
param("tension", 0.68, 0.2, 1.0);
param("drift", 0.18, 0.0, 0.5);

function draw(t) {
  // Warm plaster ground (#D9D6CE)
  background(0.851, 0.839, 0.808);
  const w = width;
  const h = height;
  const cx = w * 0.5;
  const cy = h * 0.5;
  const sway = sin(t * 0.45) * drift * 18.0;

  // Fine architectural drafting grid & registration hairlines
  strokeWeight(0.8);
  for (let i = 1; i < 8; i++) {
    const gx = (w / 8) * i;
    const gy = (h / 8) * i;
    stroke(0.42, 0.41, 0.38, 0.12);
    line(gx, w * 0.06, gx, h - w * 0.06);
    line(w * 0.06, gy, w - w * 0.06, gy);
  }

  // Outer constructivist margin frame
  noFill();
  stroke(0.14, 0.14, 0.16, 0.35);
  strokeWeight(1.4);
  rect(w * 0.055, h * 0.055, w * 0.89, h * 0.89);

  // Lower-left monumental oxblood planetary arc (#5A171C)
  noStroke();
  fill(0.353, 0.090, 0.110, 0.96);
  circle(w * 0.24, h * 0.96, w * 0.52);

  // Inner concentric tonal ring inside lower arc
  noFill();
  stroke(0.24, 0.05, 0.07, 0.65);
  strokeWeight(2.5);
  circle(w * 0.24, h * 0.96, w * 0.36);

  // Upper-left floating oxblood disc
  noStroke();
  fill(0.353, 0.090, 0.110, 0.94);
  circle(w * 0.26 + sway * 0.3, h * 0.22, w * 0.13);

  // Vermilion diagonal tension bars behind central prism (#B31D28)
  const ang = -tilt * 1.15;
  const dx = cos(ang);
  const dy = sin(ang);
  const nx = -dy;
  const ny = dx;

  function drawQuad(x0, y0, x1, y1, x2, y2, x3, y3, r, g, b, a) {
    fill(r, g, b, a);
    beginShape();
    vertex(x0, y0);
    vertex(x1, y1);
    vertex(x2, y2);
    vertex(x3, y3);
    endShape(CLOSE);
  }

  // Primary crimson diagonal bar
  const bx = cx + w * 0.10 + sway * 0.5;
  const by = cy - h * 0.04;
  const blen = w * 0.42 * tension;
  const bw = w * 0.028;
  drawQuad(
    bx - dx * blen * 0.45 - nx * bw, by - dy * blen * 0.45 - ny * bw,
    bx + dx * blen * 0.55 - nx * bw, by + dy * blen * 0.55 - ny * bw,
    bx + dx * blen * 0.55 + nx * bw, by + dy * blen * 0.55 + ny * bw,
    bx - dx * blen * 0.45 + nx * bw, by - dy * blen * 0.45 + ny * bw,
    0.702, 0.114, 0.157, 0.95
  );

  // Counter-diagonal crimson bar
  const cang = 0.92 + tilt * 0.3;
  const cdx = cos(cang);
  const cdy = sin(cang);
  const cnx = -cdy;
  const cny = cdx;
  const cx2 = cx + w * 0.14 - sway * 0.4;
  const cy2 = cy + h * 0.03;
  const clen = w * 0.34 * tension;
  const cw2 = w * 0.022;
  drawQuad(
    cx2 - cdx * clen * 0.5 - cnx * cw2, cy2 - cdy * clen * 0.5 - cny * cw2,
    cx2 + cdx * clen * 0.5 - cnx * cw2, cy2 + cdy * clen * 0.5 - cny * cw2,
    cx2 + cdx * clen * 0.5 + cnx * cw2, cy2 + cdy * clen * 0.5 + cny * cw2,
    cx2 - cdx * clen * 0.5 + cnx * cw2, cy2 - cdy * clen * 0.5 + cny * cw2,
    0.702, 0.114, 0.157, 0.92
  );

  // Central axonometric floating prism (3 shaded faces)
  const px = cx + w * 0.08 + sway * 0.6;
  const py = cy - h * 0.18;
  const pw = w * 0.15;
  const ph = h * 0.19;
  const ax = w * 0.08;
  const ay = -h * 0.055;

  // Top face (light slate)
  drawQuad(
    px - pw * 0.5, py - ph * 0.25,
    px + pw * 0.25, py - ph * 0.48,
    px + pw * 0.25 + ax, py - ph * 0.48 + ay,
    px - pw * 0.5 + ax, py - ph * 0.25 + ay,
    0.58, 0.59, 0.61, 0.98
  );
  // Left face (medium slate)
  drawQuad(
    px - pw * 0.5, py - ph * 0.25,
    px + pw * 0.25, py - ph * 0.48,
    px + pw * 0.25, py + ph * 0.45,
    px - pw * 0.5, py + ph * 0.68,
    0.34, 0.35, 0.38, 0.98
  );
  // Right shadow face (deep charcoal)
  drawQuad(
    px + pw * 0.25, py - ph * 0.48,
    px + pw * 0.25 + ax, py - ph * 0.48 + ay,
    px + pw * 0.25 + ax, py + ph * 0.45 + ay,
    px + pw * 0.25, py + ph * 0.45,
    0.133, 0.141, 0.157, 0.98
  );

  // Suspended structural steel beams & cantilevers
  for (let i = 0; i < beams; i++) {
    const u = i / max(1, beams - 1);
    const rx = w * (0.28 + u * 0.46) + sin(t * 0.35 + i) * drift * 8.0;
    const ry = h * (0.44 + ((i * 37) % 100) / 310.0);
    const len = w * (0.12 + 0.14 * ((i % 3) / 2.0));
    const thick = w * (0.011 + 0.008 * (i % 2));
    const ba = 1.22 + (i % 3 - 1) * 0.14;
    const bdx = cos(ba);
    const bdy = sin(ba);
    const bnx = -bdy;
    const bny = bdx;
    const colTone = (i % 2 === 0) ? 0.14 : 0.42;
    drawQuad(
      rx - bdx * len * 0.5 - bnx * thick, ry - bdy * len * 0.5 - bny * thick,
      rx + bdx * len * 0.5 - bnx * thick, ry + bdy * len * 0.5 - bny * thick,
      rx + bdx * len * 0.5 + bnx * thick, ry + bdy * len * 0.5 + bny * thick,
      rx - bdx * len * 0.5 + bnx * thick, ry - bdy * len * 0.5 + bny * thick,
      colTone, colTone + 0.01, colTone + 0.02, 0.95
    );
  }

  // Left cantilever dark slab
  drawQuad(
    w * 0.055, h * 0.46,
    w * 0.24, h * 0.42,
    w * 0.26, h * 0.53,
    w * 0.055, h * 0.58,
    0.16, 0.17, 0.20, 0.96
  );

  // Right oblique burgundy/vermilion wedge
  drawQuad(
    w * 0.84, h * 0.35,
    w * 0.945, h * 0.48,
    w * 0.945, h * 0.68,
    w * 0.78, h * 0.47,
    0.29, 0.09, 0.10, 0.96
  );

  // Fine drafting vectors & crosshairs
  stroke(0.133, 0.141, 0.157, 0.85);
  strokeWeight(1.5);
  line(w * 0.20, h * 0.25, w * 0.31, h * 0.35);
  line(w * 0.12, h * 0.84, w * 0.23, h * 0.79);
  stroke(0.702, 0.114, 0.157, 0.90);
  line(w * 0.11, h * 0.82, w * 0.19, h * 0.83);
}
"""
    },
    {
        "slug": "penrose-kite-dart",
        "title": "Penrose Kite Dart",
        "description": "Aperiodic five-fold Penrose P2 kite-and-dart stone tessellation with slate granite facets and inlaid limestone Ammann matching arcs.",
        "tags": ["penrose", "aperiodic", "tiling", "geometry", "stone", "sketch"],
        "code": """// Penrose Kite Dart - Infinite Library (Sketch 2D)
param("depth", 4, 3, 5);
param("arcWidth", 0.14, 0.05, 0.24);
param("contrast", 0.75, 0.3, 1.0);
param("pulse", 0.15, 0.0, 0.5);

function draw(t) {
  // Deep slate granite ground (#3B3E42)
  background(0.231, 0.243, 0.259);
  const w = width;
  const h = height;
  const cx = w * 0.5;
  const cy = h * 0.5;
  const phi = (1.0 + sqrt(5.0)) * 0.5;
  const invPhi = 1.0 / phi;

  // Build 10-fold sun wheel of Robinson triangles (type 0 = half-kite, type 1 = half-dart)
  let tris = [];
  const R = w * 0.62;
  for (let i = 0; i < 10; i++) {
    const a1 = (i * PI) / 5.0;
    const a2 = ((i + 1) * PI) / 5.0;
    const b = [cx + R * cos(a1), cy + R * sin(a1)];
    const c = [cx + R * cos(a2), cy + R * sin(a2)];
    if (i % 2 === 0) {
      tris.push([0, [cx, cy], c, b]);
    } else {
      tris.push([0, [cx, cy], b, c]);
    }
  }

  function lerpPt(p, q, s) {
    return [p[0] + (q[0] - p[0]) * s, p[1] + (q[1] - p[1]) * s];
  }

  const levels = floor(depth);
  for (let d = 0; d < levels; d++) {
    const next = [];
    for (let k = 0; k < tris.length; k++) {
      const tri = tris[k];
      const kind = tri[0];
      const A = tri[1];
      const B = tri[2];
      const C = tri[3];
      if (kind === 0) {
        // Subdivide half-kite (thin acute Robinson triangle)
        const P = lerpPt(A, B, invPhi);
        next.push([0, C, P, B]);
        next.push([1, P, C, A]);
      } else {
        // Subdivide half-dart (obtuse Robinson triangle)
        const Q = lerpPt(B, A, invPhi);
        const R2 = lerpPt(B, C, invPhi);
        next.push([1, R2, C, A]);
        next.push([0, Q, R2, B]);
        next.push([0, R2, Q, A]);
      }
    }
    tris = next;
  }

  // Draw granite facets & inlaid pale limestone Ammann matching arcs
  const breath = sin(t * 0.6) * pulse * 0.08;
  for (let k = 0; k < tris.length; k++) {
    const tri = tris[k];
    const kind = tri[0];
    const A = tri[1];
    const B = tri[2];
    const C = tri[3];

    // Subtle granite tonal variation per tile
    const dist = sqrt((A[0] - cx) * (A[0] - cx) + (A[1] - cy) * (A[1] - cy)) / R;
    const grain = ((k * 73) % 19) / 19.0 * 0.05;
    if (kind === 0) {
      const s = 0.34 + 0.08 * (1.0 - dist) * contrast + grain;
      fill(s, s + 0.01, s + 0.02, 0.98);
    } else {
      const s = 0.24 + 0.06 * (1.0 - dist) * contrast + grain;
      fill(s, s + 0.01, s + 0.02, 0.98);
    }
    stroke(0.16, 0.17, 0.19, 0.85);
    strokeWeight(1.1);
    beginShape();
    vertex(A[0], A[1]);
    vertex(B[0], B[1]);
    vertex(C[0], C[1]);
    endShape(CLOSE);

    // Inlaid limestone matching arc across each tile
    const e1 = lerpPt(A, B, 0.382 + breath);
    const e2 = lerpPt(A, C, 0.382 + breath);
    const e3 = lerpPt(B, C, 0.618 - breath);
    noFill();
    stroke(0.843, 0.847, 0.831, 0.86);
    strokeWeight(max(1.2, w * arcWidth * 0.022));
    if (kind === 0) {
      const mid = lerpPt(e1, e2, 0.5);
      const ctrl = lerpPt(A, mid, 1.18);
      line(e1[0], e1[1], ctrl[0], ctrl[1]);
      line(ctrl[0], ctrl[1], e2[0], e2[1]);
    } else {
      const mid = lerpPt(e1, e3, 0.5);
      const ctrl = lerpPt(B, mid, 1.12);
      line(e1[0], e1[1], ctrl[0], ctrl[1]);
      line(ctrl[0], ctrl[1], e3[0], e3[1]);
    }
  }

  // Subtle architectural border framing
  noFill();
  stroke(0.843, 0.847, 0.831, 0.35);
  strokeWeight(2.0);
  rect(w * 0.04, h * 0.04, w * 0.92, h * 0.92);
}
"""
    },
]

# -------------------------------------------------------------
# 2. Sketch 3D Sources
# -------------------------------------------------------------
SKETCH_3D_ITEMS = [
    {
        "slug": "nervi-ferrocement-vault-3d",
        "title": "Nervi Ferrocement Vault 3D",
        "description": "Pier Luigi Nervi ribbed ferrocement concrete dome with intersecting spiral lamella ribs, perimeter buttress piers, and central oculus ring.",
        "tags": ["nervi", "ferrocement", "vault", "architecture", "brutalist", "3d"],
        "code": """// Nervi Ferrocement Vault 3D - Infinite Library (Sketch 3D)
param("ribs", 18, 12, 24);
param("rings", 8, 5, 11);
param("rise", 1.15, 0.7, 1.5);

function draw(t) {
  const yaw = 0.38 + sin(t * 0.22) * 0.14;
  rotateY(yaw);
  rotateX(0.24);

  // Dark slate architectural plinth
  push();
  translate(0, -1.10, 0);
  fill(0.18, 0.19, 0.21);
  box(3.8, 0.14, 3.8);
  pop();

  // Perimeter buttress piers around circular ring
  const R = 1.65;
  for (let i = 0; i < ribs; i++) {
    const a = (i / ribs) * 2.0 * PI;
    const px = cos(a) * R;
    const pz = sin(a) * R;
    push();
    translate(px, -0.78, pz);
    rotateY(-a);
    rotateZ(0.22);
    fill(0.714, 0.384, 0.282); // Terracotta Roman pier accent
    box(0.08, 0.65, 0.12);
    pop();
  }

  // Intersecting clockwise & counter-clockwise ferrocement lamella ribs
  for (let r = 0; r < rings; r++) {
    const u0 = r / rings;
    const u1 = (r + 1) / rings;
    const uMid = (u0 + u1) * 0.5;
    const rad = R * (1.0 - uMid * 0.78);
    const y = -0.52 + rise * sin(uMid * PI * 0.52) * 1.15;
    const nextRad = R * (1.0 - u1 * 0.78);
    const nextY = -0.52 + rise * sin(u1 * PI * 0.52) * 1.15;

    // Circumferential precast compression ring
    for (let i = 0; i < ribs; i++) {
      const a = (i / ribs) * 2.0 * PI;
      const rx = cos(a) * rad;
      const rz = sin(a) * rad;

      // Spiral rib A (+twist)
      push();
      translate(rx, y, rz);
      rotateY(-a + 0.55);
      rotateZ(-0.42 * (1.0 - uMid * 0.5));
      const shade = 0.78 + 0.14 * uMid;
      fill(shade * 0.96, shade * 0.94, shade * 0.90);
      box(0.055, 0.24 * (1.0 - uMid * 0.35), 0.075);
      pop();

      // Spiral rib B (-twist)
      push();
      translate(rx, y, rz);
      rotateY(-a - 0.55);
      rotateZ(-0.42 * (1.0 - uMid * 0.5));
      fill(shade * 0.88, shade * 0.86, shade * 0.83);
      box(0.055, 0.24 * (1.0 - uMid * 0.35), 0.075);
      pop();
    }
  }

  // Central travertine oculus compression ring
  push();
  translate(0, -0.52 + rise * 1.12, 0);
  rotateX(PI * 0.5);
  fill(0.847, 0.839, 0.816);
  torus(0.38, 0.055);
  pop();

  // Inner acoustic oculus lantern ribs
  for (let i = 0; i < 12; i++) {
    const a = (i / 12) * 2.0 * PI;
    push();
    translate(cos(a) * 0.24, -0.52 + rise * 1.18, sin(a) * 0.24);
    rotateY(-a);
    fill(0.714, 0.384, 0.282);
    box(0.28, 0.04, 0.04);
    pop();
  }
}
"""
    },
    {
        "slug": "frei-otto-tensile-net-3d",
        "title": "Frei Otto Tensile Net 3D",
        "description": "Frei Otto anticlastic hyperbolic saddle cable-net pavilion with inclined steel masts, tensioned perimeter cables, and suspended membrane grid.",
        "tags": ["frei-otto", "tensile", "saddle", "architecture", "minimal-surface", "3d"],
        "code": """// Frei Otto Tensile Net 3D - Infinite Library (Sketch 3D)
param("grid", 14, 10, 18);
param("saddle", 0.52, 0.25, 0.85);
param("mastH", 1.35, 0.9, 1.7);

function draw(t) {
  const yaw = 0.52 + sin(t * 0.20) * 0.16;
  rotateY(yaw);
  rotateX(0.28);

  // Dark charcoal architectural site base
  push();
  translate(0, -0.95, 0);
  fill(0.14, 0.15, 0.17);
  box(3.9, 0.12, 3.9);
  pop();

  // 4 inclined steel compression masts at alternating high/low saddle corners
  const corners = [
    [-1.45,  1.0, -1.45,  0.18,  0.18],
    [ 1.45,  1.0,  1.45, -0.18, -0.18],
    [-1.45, -0.25,  1.45,  0.15, -0.15],
    [ 1.45, -0.25, -1.45, -0.15,  0.15]
  ];
  for (let i = 0; i < 4; i++) {
    const c = corners[i];
    const topY = -0.88 + mastH * (c[1] > 0 ? 1.0 : 0.45);
    push();
    translate(c[0] * 0.88, (-0.88 + topY) * 0.5, c[2] * 0.88);
    rotateZ(c[3]);
    rotateX(c[4]);
    fill(0.28, 0.30, 0.33);
    cylinder(0.038, abs(topY + 0.88));
    pop();

    // Anchor tie-back foot
    push();
    translate(c[0], -0.86, c[2]);
    fill(0.76, 0.45, 0.26);
    box(0.14, 0.10, 0.14);
    pop();
  }

  // Anticlastic hyperbolic-paraboloid cable-net membrane: y = saddle * (u*v)
  const n = floor(grid);
  const span = 1.32;
  for (let ix = 0; ix < n; ix++) {
    const u = (ix / (n - 1)) * 2.0 - 1.0;
    for (let iz = 0; iz < n; iz++) {
      const v = (iz / (n - 1)) * 2.0 - 1.0;
      const x = u * span;
      const z = v * span;
      const y = 0.08 + saddle * (u * u - v * v) * 0.85;

      // Membrane node / PTFE canopy cell
      push();
      translate(x, y, z);
      const tiltX = -saddle * v * 0.9;
      const tiltZ = saddle * u * 0.9;
      rotateX(tiltX);
      rotateZ(tiltZ);
      const light = 0.72 + 0.22 * (u * u - v * v);
      fill(light * 0.96, light * 0.94, light * 0.88);
      box(span * 1.75 / n, 0.025, span * 1.75 / n);
      pop();

      // Tensioned steel cable ribs along U and V
      if (ix % 2 === 0) {
        push();
        translate(x, y + 0.015, z);
        rotateX(-saddle * v * 0.9);
        fill(0.24, 0.26, 0.29);
        box(0.018, 0.018, span * 2.1 / n);
        pop();
      }
      if (iz % 2 === 0) {
        push();
        translate(x, y + 0.015, z);
        rotateZ(saddle * u * 0.9);
        fill(0.24, 0.26, 0.29);
        box(span * 2.1 / n, 0.018, 0.018);
        pop();
      }
    }
  }
}
"""
    },
]

# -------------------------------------------------------------
# 3. Field Synth Sources
# -------------------------------------------------------------
SYNTH_ITEMS = [
    {
        "slug": "buchla-easel-wavefold-synth",
        "title": "Buchla Easel Wavefold Synth",
        "description": "West-Coast complex oscillator with linear through-zero FM modulation, 5-stage Buchla wavefolder, and vactrol lowpass gate decay.",
        "tags": ["buchla", "west-coast", "wavefolder", "fm", "lpg", "synth"],
        "params": {"fold": 0.68, "fm": 0.42, "timbre": 0.60, "decay": 0.55},
        "code": """# Buchla Easel Wavefold Synth (Field Synth)
param float fold = 0.68 [0.0, 1.0];
param float fm = 0.42 [0.0, 1.0];
param float timbre = 0.60 [0.1, 1.0];
param float decay = 0.55 [0.1, 1.0];

state float p1 = 0; state float p2 = 0;
state float env = 0; state float pg = 0; state float lp = 0;

if (gate > 0.5 && pg <= 0.5) { env = 1.0; }
pg = gate;
# Vactrol-style fast-attack, organic exponential decay
env = env * (0.9988 + 0.0010 * decay);
if (gate > 0.5 && env < 0.25) { env = env + (0.35 - env) * 0.002; }

# Linear FM modulator at 1.5x harmonic ratio
p2 = (p2 + freq * 1.5 / sr) % 1.0;
modsig = sin(6.2831853 * p2) * fm * 1.8 * (0.3 + 0.7 * env);

# Carrier phase + West-Coast 5-stage sine wavefolder
p1 = (p1 + freq / sr) % 1.0;
car = sin(6.2831853 * p1 + modsig);
drive = 1.0 + fold * 4.5 * (0.25 + 0.75 * env);
folded = sin(car * drive * 1.5707963) + 0.35 * sin(car * drive * 3.1415926);

# Vactrol lowpass gate couples amplitude & brightness
cut = clamp(0.08 + 0.68 * timbre * env, 0.05, 0.85);
lp = lp + cut * (folded - lp);
shaped = lp / (1.0 + abs(lp * 0.4));
out = clamp(shaped * (0.14 + 0.86 * env) * 0.62, -0.92, 0.92);
"""
    },
    {
        "slug": "casio-cz-phase-dist-synth",
        "title": "Casio CZ Phase Dist Synth",
        "description": "Phase-distortion resonant synthesizer using a piecewise-kinked phase transfer function and decaying harmonic resonance envelope.",
        "tags": ["casio", "phase-distortion", "cz", "digital", "resonant", "synth"],
        "params": {"distort": 0.72, "res": 0.58, "detune": 0.35, "decay": 0.60},
        "code": """# Casio CZ Phase Dist Synth (Field Synth)
param float distort = 0.72 [0.0, 1.0];
param float res = 0.58 [0.0, 1.0];
param float detune = 0.35 [0.0, 1.0];
param float decay = 0.60 [0.1, 1.0];

state float p1 = 0; state float p2 = 0;
state float env = 0; state float pg = 0; state float lp = 0;

if (gate > 0.5 && pg <= 0.5) { env = 1.0; }
pg = gate;
env = env * (0.9990 + 0.0007 * decay);
if (gate > 0.5 && env < 0.25) { env = env + (0.32 - env) * 0.002; }

p1 = (p1 + freq / sr) % 1.0;
p2 = (p2 + freq * (1.0 + 0.004 * detune) / sr) % 1.0;

# Phase-distortion warp + resonant window carrier
amt = distort * (0.35 + 0.65 * env) * 0.38;
w1 = p1 + amt * sin(6.2831853 * p1);
w2 = p2 + amt * sin(6.2831853 * p2);
win = (1.0 - p1) * sin(6.2831853 * w1 * (1.0 + 2.0 * res * env));
sig = 0.55 * cos(6.2831853 * w1) + 0.40 * cos(6.2831853 * w2) + 0.45 * win;

lp = lp + 0.48 * (sig - lp);
shaped = lp / (1.0 + abs(lp * 0.35));
out = clamp(shaped * (0.14 + 0.86 * env) * 0.58, -0.92, 0.92);
"""
    },
]

# -------------------------------------------------------------
# 4. Field Effects Sources
# -------------------------------------------------------------
FX_ITEMS = [
    {
        "slug": "barberpole-dispersion-fx",
        "title": "Barberpole Dispersion FX",
        "description": "Six-stage allpass dispersion phaser with continuous upward sweep, warm feedback saturation, and resonant harmonic notches.",
        "tags": ["phaser", "allpass", "barberpole", "dispersion", "modulation", "fx"],
        "params": {"mix": 0.58, "rate": 0.45, "feedback": 0.62, "spread": 0.70},
        "code": """# Barberpole Dispersion FX (Field Effect)
param float mix = 0.58 [0.0, 1.0];
param float rate = 0.45 [0.05, 1.0];
param float feedback = 0.62 [0.0, 0.9];
param float spread = 0.70 [0.1, 1.0];

state float p1 = 0; state float p2 = 0;
state float s1 = 0; state float s2 = 0; state float s3 = 0;
state float s4 = 0; state float s5 = 0; state float s6 = 0;
state float fb = 0;

p1 = (p1 + (0.18 + 1.1 * rate) / sr) % 1.0;
p2 = (p1 + 0.5) % 1.0;

# Dual-phase coefficients for continuous Shepard-like sweep
c1 = -0.35 - 0.52 * sin(3.1415926 * p1) * spread;
c2 = -0.35 - 0.52 * sin(3.1415926 * p2) * spread;

x = in + fb * clamp(feedback * 0.68, 0.0, 0.78);

y1 = c1 * x + s1; s1 = x - c1 * y1;
y2 = c1 * y1 + s2; s2 = y1 - c1 * y2;
y3 = c1 * y2 + s3; s3 = y2 - c1 * y3;
y4 = c2 * y3 + s4; s4 = y3 - c2 * y4;
y5 = c2 * y4 + s5; s5 = y4 - c2 * y5;
y6 = c2 * y5 + s6; s6 = y5 - c2 * y6;

fb = y6 / (1.0 + abs(y6 * 0.45));
wet = y6 * 0.65 + y3 * 0.35;
out = clamp((in * (1.0 - mix * 0.4) + wet * mix * 0.85) * 0.58, -0.92, 0.92);
"""
    },
    {
        "slug": "solari-relay-clockwork-fx",
        "title": "Solari Relay Clockwork FX",
        "description": "Mechanical split-flap relay-switched rhythmic tapped delay with clockwork flutter, soft-clipped feedback, and bandpass coloration.",
        "tags": ["solari", "relay", "delay", "clockwork", "mechanical", "fx"],
        "params": {"mix": 0.52, "feedback": 0.58, "flutter": 0.45, "tone": 0.60},
        "code": """# Solari Relay Clockwork FX (Field Effect)
param float mix = 0.52 [0.0, 1.0];
param float feedback = 0.58 [0.0, 0.9];
param float flutter = 0.45 [0.0, 1.0];
param float tone = 0.60 [0.1, 1.0];

state float lfo = 0; state float step = 0;
state float d1 = 0; state float d2 = 0; state float d3 = 0; state float d4 = 0;
state float lp = 0; state float hp = 0; state float fb = 0;

# Clockwork relay pulse & mechanical wow/flutter
lfo = (lfo + 3.4 / sr) % 1.0;
step = (step + 0.85 / sr) % 1.0;
relay = 0.54;
if (step < 0.5) { relay = 0.82; }
flut = sin(6.2831853 * lfo) * flutter * 0.14;

x = in + fb * clamp(feedback * 0.68, 0.0, 0.78);

# Cascaded allpass + micro-tap delay dispersion
a1 = 0.65 + flut;
y1 = -a1 * x + d1; d1 = x + a1 * y1;
y2 = -0.58 * y1 + d2; d2 = y1 + 0.58 * y2;
y3 = -0.62 * y2 + d3; d3 = y2 + 0.62 * y3;
y4 = -0.51 * y3 + d4; d4 = y3 + 0.51 * y4;

# Mechanical bandpass coloration & tape saturation
lp = lp + clamp(0.18 + 0.55 * tone, 0.1, 0.85) * (y4 - lp);
hp = hp + 0.025 * (lp - hp);
colored = (lp - hp) * relay;
fb = colored / (1.0 + abs(colored * 0.4));
out = clamp((in * (1.0 - mix * 0.4) + fb * mix * 0.92) * 0.56, -0.92, 0.92);
"""
    },
]

# -------------------------------------------------------------
# 5. Field Pixel + WebGL Embeds
# -------------------------------------------------------------
PIXEL_ITEMS = [
    {
        "slug": "lichtenberg-corona-discharge",
        "title": "Lichtenberg Corona Discharge",
        "description": "High-voltage Lichtenberg dielectric breakdown filaments with multi-octave ridge lightning, deep midnight acrylic, and ice-cyan corona tips.",
        "embed_desc": "Branching high-voltage Lichtenberg dielectric breakdown filaments with audio-reactive cobalt arcs and ice-cyan corona tips.",
        "tags": ["lichtenberg", "dielectric", "plasma", "fractal", "filament", "pixel"],
        "params": {"branch": 3.8, "corona": 1.4, "twist": 0.55},
        "code": """# Lichtenberg Corona Discharge (Field Pixel)
param float branch = 3.8 [1.5, 6.0];
param float corona = 1.4 [0.5, 2.5];
param float twist = 0.55 [0.0, 1.2];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
r = length(p) + 0.001;
ang = atan2(p.y, p.x);
ph = t * 0.35;

# Unrolled 4-octave ridge-filament dielectric breakdown field
q = p * branch;
w1 = sin(q.x * 2.1 + cos(q.y * 2.3 + ph) * 1.4) + cos(q.y * 2.0 - sin(q.x * 1.9 - ph) * 1.2);
q2 = q * 2.15 + vec2(w1 * twist, -w1 * twist * 0.8);
w2 = sin(q2.x * 2.3 + cos(q2.y * 2.1 - ph * 1.2)) + cos(q2.y * 2.4 + sin(q2.x * 1.8));
q3 = q2 * 2.25 + vec2(-w2 * 0.6, w2 * 0.55);
w3 = sin(q3.x * 2.4 + ph * 0.7) + cos(q3.y * 2.5 - ph * 0.5);
q4 = q3 * 2.1 + vec2(w3 * 0.45, -w3 * 0.45);
w4 = sin(q4.x * 2.2) + cos(q4.y * 2.3);

# Sharp ridge-lightning filaments radiating from central electrode
radial = sin(ang * 7.0 + w1 * 1.6 + ph * 0.4) * 0.5 + 0.5;
ridge1 = exp(-abs(w1 + w2 * 0.55) * 4.2);
ridge2 = exp(-abs(w2 + w3 * 0.65) * 5.8);
ridge3 = exp(-abs(w3 + w4 * 0.7) * 7.5);

arc = (ridge1 * 0.55 + ridge2 * 0.45 + ridge3 * 0.38) * (0.45 + 0.55 * radial) * smoothstep(0.85, 0.05, r);
core = exp(-r * 6.5) * 0.85;

# Palette from reference: midnight dielectric (#040B24), electric cobalt (#0A4AD8), ice-cyan (#6CE5FF)
midnight = vec3(0.016, 0.043, 0.141);
cobalt = vec3(0.039, 0.290, 0.847);
cyan = vec3(0.424, 0.898, 1.000);

rgb = midnight + cobalt * clamp(arc * 1.35 * corona, 0.0, 1.4);
rgb += cyan * (pow(clamp(arc * corona, 0.0, 1.0), 2.4) * 0.95 + core * 0.65);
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
  float aspect = u_res.x / max(1.0, u_res.y);
  vec2 p = vec2((v_uv.x - 0.5) * aspect, v_uv.y - 0.5);
  float r = length(p) + 0.001;
  float ang = atan(p.y, p.x);
  float ph = t * 0.35 + audio_bass * 0.65;

  float branch = 3.8 + audio_mid * 1.2;
  float twist = 0.55 + audio_high * 0.55;
  float corona = 1.4 + audio_bass * 0.9 + audio_high * 0.6;

  vec2 q = p * branch;
  float w1 = sin(q.x * 2.1 + cos(q.y * 2.3 + ph) * 1.4) + cos(q.y * 2.0 - sin(q.x * 1.9 - ph) * 1.2);
  vec2 q2 = q * 2.15 + vec2(w1 * twist, -w1 * twist * 0.8);
  float w2 = sin(q2.x * 2.3 + cos(q2.y * 2.1 - ph * 1.2)) + cos(q2.y * 2.4 + sin(q2.x * 1.8));
  vec2 q3 = q2 * 2.25 + vec2(-w2 * 0.6, w2 * 0.55);
  float w3 = sin(q3.x * 2.4 + ph * 0.7) + cos(q3.y * 2.5 - ph * 0.5);
  vec2 q4 = q3 * 2.1 + vec2(w3 * 0.45, -w3 * 0.45);
  float w4 = sin(q4.x * 2.2) + cos(q4.y * 2.3);

  float radial = sin(ang * 7.0 + w1 * 1.6 + ph * 0.4) * 0.5 + 0.5;
  float ridge1 = exp(-abs(w1 + w2 * 0.55) * 4.2);
  float ridge2 = exp(-abs(w2 + w3 * 0.65) * 5.8);
  float ridge3 = exp(-abs(w3 + w4 * 0.7) * 7.5);

  float arc = (ridge1 * 0.55 + ridge2 * 0.45 + ridge3 * 0.38) * (0.45 + 0.55 * radial) * smoothstep(0.85, 0.05, r);
  float core = exp(-r * (6.5 - audio_bass * 2.0)) * (0.85 + audio_bass * 0.5);

  vec3 midnight = vec3(0.016, 0.043, 0.141);
  vec3 cobalt = vec3(0.039, 0.290, 0.847);
  vec3 cyan = vec3(0.424, 0.898, 1.000);

  vec3 rgb = midnight + cobalt * clamp(arc * 1.35 * corona, 0.0, 1.4);
  rgb += cyan * (pow(clamp(arc * corona, 0.0, 1.0), 2.4) * 0.95 + core * 0.65);
  gl_FragColor = vec4(clamp(rgb, 0.0, 1.0), 1.0);
}"""
    },
    {
        "slug": "rayleigh-benard-convection",
        "title": "Rayleigh-Benard Convection",
        "description": "Hexagonal Rayleigh-Benard thermal convection cells and ascending fluid plume rolls in warm charcoal, umber, amber, and ivory.",
        "embed_desc": "Hexagonal Rayleigh-Benard thermal convection cells and ascending fluid plumes with audio-reactive convective rolls.",
        "tags": ["convection", "benard", "thermal", "fluid", "hexagonal", "pixel"],
        "params": {"cells": 8.0, "plume": 1.35, "roll": 0.45},
        "code": """# Rayleigh-Benard Convection (Field Pixel)
param float cells = 8.0 [4.0, 16.0];
param float plume = 1.35 [0.5, 2.5];
param float roll = 0.45 [0.0, 1.0];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
ph = t * 0.4;

# 3-wave hexagonal lattice interference (Rayleigh-Benard stability modes)
k1 = vec2(1.0, 0.0);
k2 = vec2(-0.5, 0.8660254);
k3 = vec2(-0.5, -0.8660254);

# Slow convective roll advection
adv = vec2(sin(p.y * 6.5 + ph), cos(p.x * 6.2 - ph * 0.8)) * 0.14 * roll;
q = (p + adv) * cells;

m1 = cos(dot(q, k1) * 3.1415926 + ph * 0.3);
m2 = cos(dot(q, k2) * 3.1415926 - ph * 0.25);
m3 = cos(dot(q, k3) * 3.1415926 + ph * 0.2);

# Hexagonal cell core vs descending cooled cell walls
hexField = (m1 + m2 + m3) / 3.0;
subHarmonic = cos(dot(q * 2.0, k1 + k2) * 3.1415926 + hexField * 2.2) * 0.25;
temp = clamp((hexField + subHarmonic) * 0.5 * plume + 0.5, 0.0, 1.0);

wall = exp(-abs(hexField + 0.15) * 6.0);
crest = smoothstep(0.55, 0.96, temp);

# Thermal schlieren palette: charcoal (#161412), umber (#4A3A2C), amber (#C87D32), ivory (#F4EAD5)
charcoal = vec3(0.086, 0.078, 0.071);
umber = vec3(0.290, 0.227, 0.173);
amber = vec3(0.784, 0.490, 0.196);
ivory = vec3(0.957, 0.918, 0.835);

rgb = mix(charcoal, umber, smoothstep(0.10, 0.52, temp));
rgb = mix(rgb, amber, smoothstep(0.45, 0.82, temp));
rgb = mix(rgb, ivory, crest * 0.90);
rgb = mix(rgb, charcoal * 0.7, wall * 0.55);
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
  float aspect = u_res.x / max(1.0, u_res.y);
  vec2 p = vec2((v_uv.x - 0.5) * aspect, v_uv.y - 0.5);
  float ph = t * 0.4 + audio_bass * 0.5;

  float cells = 8.0 + audio_mid * 2.0;
  float plume = 1.35 + audio_bass * 0.65;
  float roll = 0.45 + audio_high * 0.55;

  vec2 k1 = vec2(1.0, 0.0);
  vec2 k2 = vec2(-0.5, 0.8660254);
  vec2 k3 = vec2(-0.5, -0.8660254);

  vec2 adv = vec2(sin(p.y * 6.5 + ph), cos(p.x * 6.2 - ph * 0.8)) * 0.14 * roll;
  vec2 q = (p + adv) * cells;

  float m1 = cos(dot(q, k1) * 3.1415926 + ph * 0.3);
  float m2 = cos(dot(q, k2) * 3.1415926 - ph * 0.25);
  float m3 = cos(dot(q, k3) * 3.1415926 + ph * 0.2);

  float hexField = (m1 + m2 + m3) / 3.0;
  float subHarmonic = cos(dot(q * 2.0, k1 + k2) * 3.1415926 + hexField * 2.2) * 0.25;
  float temp = clamp((hexField + subHarmonic) * 0.5 * plume + 0.5, 0.0, 1.0);

  float wall = exp(-abs(hexField + 0.15) * 6.0);
  float crest = smoothstep(0.55, 0.96, temp);

  vec3 charcoal = vec3(0.086, 0.078, 0.071);
  vec3 umber = vec3(0.290, 0.227, 0.173);
  vec3 amber = vec3(0.784, 0.490, 0.196);
  vec3 ivory = vec3(0.957, 0.918, 0.835);

  vec3 rgb = mix(charcoal, umber, smoothstep(0.10, 0.52, temp));
  rgb = mix(rgb, amber, smoothstep(0.45, 0.82, temp));
  rgb = mix(rgb, ivory, crest * (0.90 + audio_high * 0.2));
  rgb = mix(rgb, charcoal * 0.7, wall * 0.55);
  gl_FragColor = vec4(clamp(rgb, 0.0, 1.0), 1.0);
}"""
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
        report.append(f"PASS [Field FX] {slug}: lufs={lufs:.2f}, peak={peak:.2f}dBFS, silence={silence}")

    # 5. Field Pixel + WebGL Embeds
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

    print("\n=== PACK 73 GATE REPORT ===")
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
