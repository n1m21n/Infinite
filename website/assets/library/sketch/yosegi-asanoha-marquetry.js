// Yosegi Asanoha Marquetry - Infinite Library (Sketch 2D)
param("cols", 6, 4, 10);
param("grain", 0.55, 0.0, 1.0);
param("shimmer", 0.35, 0.0, 1.0);
param("border", 0.85, 0.4, 1.0);

function draw(t) {
  // Aged Katsura / dark walnut ground (#22140c)
  background(0.133, 0.078, 0.047);
  const w = width;
  const h = height;
  const margin = w * 0.095;
  const innerW = w - margin * 2;
  const innerH = h - margin * 2;

  // Natural Hakone timber palette (spindle, boxwood, camphor, walnut, cedar)
  const woods = [
    [0.949, 0.898, 0.776], // Spindle (cream)
    [0.843, 0.706, 0.416], // Boxwood (ochre)
    [0.490, 0.290, 0.157], // Camphor (amber brown)
    [0.231, 0.145, 0.086], // Walnut (deep umber)
    [0.647, 0.325, 0.212]  // Chinese cedar (warm sienna)
  ];

  // Outer Ichimatsu checkerboard marquetry frame
  const step = w / 28;
  noStroke();
  for (let i = 0; i < 28; i++) {
    for (let j = 0; j < 28; j++) {
      if (i >= 2 && i <= 25 && j >= 2 && j <= 25) continue;
      const alt = (i + j) % 2;
      const c = alt === 0 ? woods[1] : woods[3];
      fill(c[0], c[1], c[2], 0.92 * border);
      rect(i * step, j * step, step + 0.5, step + 0.5);
    }
  }

  // Brass / gold mitered inner frame rule
  noFill();
  stroke(0.843, 0.706, 0.416, 0.85);
  strokeWeight(2.4);
  rect(margin - 6, margin - 6, innerW + 12, innerH + 12);

  // Hexagonal Asanoha (hemp leaf) star-facet tessellation
  const nCols = floor(cols);
  const hexR = (innerW / nCols) * 0.56;
  const dx = hexR * 1.73205;
  const dy = hexR * 1.5;
  const rows = ceil(innerH / dy) + 1;
  const startX = margin + hexR * 0.55;
  const startY = margin + hexR * 0.65;

  for (let r = 0; r < rows; r++) {
    for (let c = 0; c <= nCols; c++) {
      const cx = startX + c * dx + (r % 2 === 1 ? dx * 0.5 : 0);
      const cy = startY + r * dy;
      if (cx < margin - hexR * 0.2 || cx > w - margin + hexR * 0.2) continue;
      if (cy < margin - hexR * 0.2 || cy > h - margin + hexR * 0.2) continue;

      const phase = sin(t * 0.7 + c * 0.8 + r * 0.6) * shimmer;
      // Six diamond kites divided into 12 beveled wood-grain triangles
      for (let k = 0; k < 6; k++) {
        const a0 = (k * TAU) / 6 - PI / 6;
        const a1 = ((k + 1) * TAU) / 6 - PI / 6;
        const am = (a0 + a1) * 0.5;

        const vx0 = cx + cos(a0) * hexR;
        const vy0 = cy + sin(a0) * hexR;
        const vx1 = cx + cos(a1) * hexR;
        const vy1 = cy + sin(a1) * hexR;
        const mx = cx + cos(am) * hexR * 0.52;
        const my = cy + sin(am) * hexR * 0.52;

        // 3 facets per kite: left inner, right inner, outer chevron
        const wIdxA = (k + c + r) % 3;
        const wIdxB = (k + 2 + r) % 5;
        const colA = woods[wIdxA];
        const colB = woods[wIdxB];
        const colC = woods[(k + c * 2) % 4];
        const lift = 0.04 * phase * cos(a0 + t * 0.4);

        noStroke();
        const cl = (v) => max(0, min(1, v));
        fill(cl(colA[0] + lift), cl(colA[1] + lift), cl(colA[2] + lift));
        beginShape();
        vertex(cx, cy);
        vertex(vx0, vy0);
        vertex(mx, my);
        endShape(CLOSE);

        fill(cl(colB[0] - lift), cl(colB[1] - lift), cl(colB[2] - lift));
        beginShape();
        vertex(cx, cy);
        vertex(mx, my);
        vertex(vx1, vy1);
        endShape(CLOSE);

        fill(colC[0], colC[1], colC[2], 0.96);
        beginShape();
        vertex(vx0, vy0);
        vertex(vx1, vy1);
        vertex(mx, my);
        endShape(CLOSE);

        // Fine wood-joinery seam
        stroke(0.11, 0.06, 0.03, 0.72);
        strokeWeight(1.1);
        line(cx, cy, vx0, vy0);
        line(vx0, vy0, mx, my);
        line(vx1, vy1, mx, my);
      }
    }
  }

  // Subtle Zuku wood-grain striations across the veneer plane
  strokeWeight(1.0);
  for (let s = 0; s < 90; s++) {
    const gy = margin + (s / 90) * innerH;
    const tone = (s % 5 === 0) ? 0.08 : 0.03;
    stroke(0.95, 0.88, 0.72, tone * grain);
    line(margin, gy, w - margin, gy + sin(s * 0.6) * 2.5);
  }
}