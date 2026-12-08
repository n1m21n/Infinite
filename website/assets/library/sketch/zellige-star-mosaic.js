// Zellige Star Mosaic - Infinite Library (Sketch 2D)
param("cells", 5, 3, 8);
param("grout", 0.045, 0.015, 0.09);
param("shimmer", 0.35, 0.0, 1.0);
param("phase", 0.25, 0.0, 1.0);

function hash2(x, y) {
  const s = sin(x * 127.1 + y * 311.7) * 43758.5453;
  return s - floor(s);
}

function starPoly(cx, cy, rOut, rIn, pts, rot) {
  const n = pts * 2;
  noStroke();
  for (let i = 0; i < n; i++) {
    const a0 = rot + (i * PI) / pts;
    const a1 = rot + ((i + 1) * PI) / pts;
    const r0 = i % 2 === 0 ? rOut : rIn;
    const r1 = (i + 1) % 2 === 0 ? rOut : rIn;
    triangle(cx, cy, cx + cos(a0) * r0, cy + sin(a0) * r0, cx + cos(a1) * r1, cy + sin(a1) * r1);
  }
}

function starOutline(cx, cy, rOut, rIn, pts, rot) {
  const n = pts * 2;
  for (let i = 0; i < n; i++) {
    const a0 = rot + (i * PI) / pts;
    const a1 = rot + ((i + 1) * PI) / pts;
    const r0 = i % 2 === 0 ? rOut : rIn;
    const r1 = (i + 1) % 2 === 0 ? rOut : rIn;
    line(cx + cos(a0) * r0, cy + sin(a0) * r0, cx + cos(a1) * r1, cy + sin(a1) * r1);
  }
}

function draw(t) {
  const w = width;
  const h = height;
  // Warm carved limestone mortar ground (#DDD7CC)
  background(0.867, 0.843, 0.800);

  const n = Math.floor(cells);
  const margin = min(w, h) * 0.075;
  const span = min(w, h) - margin * 2.0;
  const step = span / n;
  const ox = (w - span) * 0.5;
  const oy = (h - span) * 0.5;

  // Recessed mortar grid hairlines
  stroke(0.62, 0.59, 0.54, 0.45);
  strokeWeight(1.2);
  for (let i = 0; i <= n; i++) {
    line(ox + i * step, oy, ox + i * step, oy + span);
    line(ox, oy + i * step, ox + span, oy + i * step);
  }

  // Palette: Cobalt, Honey Ochre, Verdigris Emerald, Obsidian Ink, Bone
  const pal = [
    [0.043, 0.173, 0.420],
    [0.702, 0.471, 0.122],
    [0.110, 0.365, 0.290],
    [0.090, 0.095, 0.110]
  ];

  const gGap = step * grout;

  // Primary 8-fold Khatam stars & interlocking saft cross tiles
  for (let gy = 0; gy < n; gy++) {
    for (let gx = 0; gx < n; gx++) {
      const cx = ox + (gx + 0.5) * step;
      const cy = oy + (gy + 0.5) * step;
      const hv = hash2(gx + 1.1, gy + 2.3);
      const wave = 0.5 + 0.5 * sin(t * 0.65 * phase + gx * 0.8 - gy * 0.6);
      const colIdx = (gx + gy) % 3;
      const c = pal[colIdx];

      // Outer octagram frame in bone glaze
      fill(0.925, 0.905, 0.865);
      starPoly(cx, cy, step * 0.47 - gGap, step * 0.33 - gGap * 0.5, 8, PI / 8.0);
      stroke(0.32, 0.29, 0.25, 0.72);
      strokeWeight(1.8);
      starOutline(cx, cy, step * 0.47 - gGap, step * 0.33 - gGap * 0.5, 8, PI / 8.0);

      // Mid glazed ceramic ring (cobalt / ochre / emerald)
      const glint = 1.0 + shimmer * 0.16 * wave;
      fill(min(1.0, c[0] * glint), min(1.0, c[1] * glint), min(1.0, c[2] * glint));
      starPoly(cx, cy, step * 0.35 - gGap * 0.5, step * 0.19, 8, 0.0);
      stroke(0.86, 0.84, 0.79, 0.92);
      strokeWeight(2.2);
      starOutline(cx, cy, step * 0.35 - gGap * 0.5, step * 0.19, 8, 0.0);

      // Inner obsidian or ochre rosette core
      const core = pal[(colIdx + 1) % 4];
      fill(core[0], core[1], core[2]);
      starPoly(cx, cy, step * 0.175, step * 0.085, 8, PI / 8.0);
      stroke(0.92, 0.90, 0.85, 0.88);
      strokeWeight(1.5);
      starOutline(cx, cy, step * 0.175, step * 0.085, 8, PI / 8.0);

      // Central hand-chiseled jewel dot
      noStroke();
      fill(0.94, 0.91, 0.84, 0.90);
      ellipse(cx, cy, step * 0.048, step * 0.048);

      // Corner kite-diamond interstitial tiles
      if (gx < n - 1 && gy < n - 1) {
        const jx = ox + (gx + 1.0) * step;
        const jy = oy + (gy + 1.0) * step;
        const ic = pal[(gx * 2 + gy + 2) % 4];
        fill(ic[0], ic[1], ic[2]);
        starPoly(jx, jy, step * 0.19 - gGap * 0.4, step * 0.095, 4, PI / 4.0);
        stroke(0.867, 0.843, 0.800, 0.95);
        strokeWeight(2.0);
        starOutline(jx, jy, step * 0.19 - gGap * 0.4, step * 0.095, 4, PI / 4.0);
      }

      // Micro ceramic craze highlight arc
      if (hv > 0.35) {
        noFill();
        stroke(1.0, 0.99, 0.96, 0.25 + 0.15 * wave);
        strokeWeight(1.1);
        ellipse(cx - step * 0.03, cy - step * 0.03, step * 0.24, step * 0.24);
      }
    }
  }

  // Outer carved cobalt border frieze
  noFill();
  stroke(0.043, 0.173, 0.420, 0.92);
  strokeWeight(step * 0.065);
  rect(ox - step * 0.06, oy - step * 0.06, span + step * 0.12, span + step * 0.12);
}
