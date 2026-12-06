// Swiss Musica Viva Grid - Infinite Library (Sketch 2D)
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
}