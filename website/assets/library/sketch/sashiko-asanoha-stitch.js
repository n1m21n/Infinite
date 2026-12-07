// Sashiko Asanoha Stitch - Infinite Library (Sketch 2D)
param("grid", 6, 3, 10);
param("dash", 0.55, 0.25, 0.85);
param("pulse", 0.18, 0.0, 0.6);

function stitchedLine(x0, y0, x1, y1, nSeg, duty, w, col) {
  stroke(col[0], col[1], col[2], col[3]);
  strokeWeight(w);
  const dx = x1 - x0;
  const dy = y1 - y0;
  for (let i = 0; i < nSeg; i++) {
    const t0 = i / nSeg;
    const t1 = min(1.0, (i + duty) / nSeg);
    line(x0 + dx * t0, y0 + dy * t0, x0 + dx * t1, y0 + dy * t1);
  }
}

function draw(t) {
  const w = width;
  const h = height;
  // Deep aizome indigo cloth (#141E36)
  background(0.078, 0.118, 0.212);

  // Subtle woven warp/weft cloth texture
  stroke(0.24, 0.32, 0.48, 0.16);
  strokeWeight(1.0);
  const weaveStep = min(w, h) / 48;
  for (let i = 0; i <= 48; i++) {
    const p = i * weaveStep;
    line(p, 0, p, h);
    line(0, p, w, p);
  }

  const n = Math.floor(grid);
  const margin = min(w, h) * 0.09;
  const cellW = (w - margin * 2) / n;
  const cellH = (h - margin * 2) / n;
  const ecru = [0.937, 0.925, 0.902, 0.92];
  const slate = [0.42, 0.54, 0.72, 0.52];
  const madder = [0.788, 0.294, 0.220, 0.94];

  // Primary & secondary sashiko asanoha (hemp-leaf) stitch lattice
  for (let j = 0; j < n; j++) {
    for (let i = 0; i < n; i++) {
      const x = margin + i * cellW;
      const y = margin + j * cellH;
      const cx = x + cellW * 0.5;
      const cy = y + cellH * 0.5;
      const breath = 1.0 + pulse * 0.08 * sin(t * 0.9 + (i + j) * 0.6);
      const rx = cellW * 0.5 * breath;
      const ry = cellH * 0.5 * breath;

      // Outer cell square frame
      stitchedLine(x, y, x + cellW, y, 6, dash, 2.0, slate);
      stitchedLine(x, y, x, y + cellH, 6, dash, 2.0, slate);

      // Diagonal diamond & star rays
      stitchedLine(cx, cy, cx - rx, cy - ry, 5, dash, 2.8, ecru);
      stitchedLine(cx, cy, cx + rx, cy - ry, 5, dash, 2.8, ecru);
      stitchedLine(cx, cy, cx - rx, cy + ry, 5, dash, 2.8, ecru);
      stitchedLine(cx, cy, cx + rx, cy + ry, 5, dash, 2.8, ecru);

      // Cardinal cross-stitches
      stitchedLine(cx - rx, cy, cx + rx, cy, 7, dash, 2.2, ecru);
      stitchedLine(cx, cy - ry, cx, cy + ry, 7, dash, 2.2, ecru);

      // Diamond counter-stitch
      stitchedLine(cx, cy - ry, cx + rx, cy, 4, dash, 1.8, slate);
      stitchedLine(cx + rx, cy, cx, cy + ry, 4, dash, 1.8, slate);
      stitchedLine(cx, cy + ry, cx - rx, cy, 4, dash, 1.8, slate);
      stitchedLine(cx - rx, cy, cx, cy - ry, 4, dash, 1.8, slate);

      // Madder-red tension knot at star center
      noStroke();
      fill(madder[0], madder[1], madder[2], madder[3]);
      circle(cx, cy, min(cellW, cellH) * 0.085);
    }
  }

  // Right & bottom border stitches
  stitchedLine(margin + n * cellW, margin, margin + n * cellW, margin + n * cellH, n * 6, dash, 2.0, slate);
  stitchedLine(margin, margin + n * cellH, margin + n * cellW, margin + n * cellH, n * 6, dash, 2.0, slate);
}
