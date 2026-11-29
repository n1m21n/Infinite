// Venetian Terrazzo Aggregate - Infinite Library (Sketch 2D)
param("chip_grid", 14, 8, 22);
param("chip_scale", 0.78, 0.45, 1.05);
param("brass_arches", 3, 1, 5);
param("drift", 0.14, 0.0, 0.6);

function hash(n) {
  let x = sin(n * 127.1 + 31.7) * 43758.5453;
  return x - floor(x);
}

function drawChip(cx, cy, r, seed, rot) {
  const verts = 5 + floor(hash(seed + 1.3) * 3);
  beginShape();
  for (let i = 0; i < verts; i++) {
    const a = rot + (i / verts) * 6.28318 + (hash(seed + i * 3.1) - 0.5) * 0.42;
    const rad = r * (0.55 + 0.55 * hash(seed + i * 7.7));
    vertex(cx + cos(a) * rad, cy + sin(a) * rad);
  }
  endShape(CLOSE);
}

function draw(t) {
  background(0.910, 0.886, 0.843);
  const w = width;
  const h = height;
  const margin = w * 0.055;
  const iw = w - margin * 2;
  const ih = h - margin * 2;
  const ph = t * drift;

  noStroke();
  fill(0.87, 0.84, 0.79, 0.6);
  rect(margin, margin, iw, ih);

  noFill();
  stroke(0.784, 0.631, 0.353);
  strokeWeight(3.2);
  const nArcs = floor(brass_arches);
  for (let a = 0; a < nArcs; a++) {
    const r = iw * (0.28 + a * 0.22);
    ellipse(w * 0.5, h * 0.5, r, r);
  }
  line(margin, h * 0.5, w - margin, h * 0.5);
  line(w * 0.5, margin, w * 0.5, h - margin);

  const n = floor(chip_grid);
  const cellW = iw / n;
  const cellH = ih / n;
  noStroke();
  for (let r = 0; r < n; r++) {
    for (let c = 0; c < n; c++) {
      const seed = r * 73.0 + c * 19.0;
      const jx = (hash(seed + 0.2) - 0.5) * cellW * 0.55;
      const jy = (hash(seed + 0.5) - 0.5) * cellH * 0.55;
      const cx = margin + (c + 0.5) * cellW + jx;
      const cy = margin + (r + 0.5) * cellH + jy;
      const rad = min(cellW, cellH) * 0.34 * chip_scale * (0.65 + 0.55 * hash(seed + 0.9));
      const rot = hash(seed + 1.7) * 6.283 + 0.15 * sin(ph + seed * 0.1);

      const tone = hash(seed + 2.3);
      if (tone < 0.34) {
        fill(0.620, 0.275, 0.196);
      } else if (tone < 0.62) {
        fill(0.169, 0.176, 0.184);
      } else if (tone < 0.84) {
        fill(0.353, 0.431, 0.345);
      } else {
        fill(0.784, 0.631, 0.353);
      }
      drawChip(cx, cy, rad, seed, rot);
    }
  }

  for (let i = 0; i < 240; i++) {
    const sx = margin + hash(i * 5.3) * iw;
    const sy = margin + hash(i * 9.7) * ih;
    const sr = 2.0 + hash(i * 2.1) * 4.5;
    if (i % 3 === 0) fill(0.169, 0.176, 0.184, 0.72);
    else if (i % 3 === 1) fill(0.620, 0.275, 0.196, 0.68);
    else fill(0.96, 0.94, 0.90, 0.85);
    ellipse(sx, sy, sr, sr * 0.85);
  }

  noFill();
  stroke(0.784, 0.631, 0.353);
  strokeWeight(4.0);
  rect(margin, margin, iw, ih);
  stroke(0.169, 0.176, 0.184, 0.8);
  strokeWeight(1.5);
  rect(margin - 6, margin - 6, iw + 12, ih + 12);
}
