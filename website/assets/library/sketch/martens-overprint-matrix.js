// Martens Overprint Matrix - Infinite Library (Sketch 2D)
param("cols", 8, 4, 14);
param("rows", 8, 4, 14);
param("shift", 0.35, 0.0, 1.0);
param("density", 0.72, 0.35, 1.0);

function draw(t) {
  // Warm archival rag paper ground (#ECE5D7)
  background(0.925, 0.898, 0.843);
  const w = width;
  const h = height;
  const margin = min(w, h) * 0.085;
  const gridW = w - margin * 2;
  const gridH = h - margin * 2;
  const nC = floor(cols);
  const nR = floor(rows);
  const cellW = gridW / nC;
  const cellH = gridH / nR;
  const ph = t * 0.25 + shift * TAU;

  // Fine letterpress furniture rule grid
  stroke(0.14, 0.12, 0.11, 0.18);
  strokeWeight(1.0);
  for (let i = 0; i <= nC; i++) {
    const x = margin + i * cellW;
    line(x, margin * 0.75, x, h - margin * 0.75);
  }
  for (let j = 0; j <= nR; j++) {
    const y = margin + j * cellH;
    line(margin * 0.75, y, w - margin * 0.75, y);
  }

  // Pass 1: Cobalt wood-type blocks & vertical bars (#2D5FA8)
  noStroke();
  for (let r = 0; r < nR; r++) {
    for (let c = 0; c < nC; c++) {
      const idx = r * nC + c;
      const hash = abs(sin(idx * 12.9898 + 4.1414) * 43758.5453) % 1;
      if (hash > density) continue;
      const x = margin + c * cellW;
      const y = margin + r * cellH;
      const pad = cellW * 0.08;
      const mode = (r + c) % 4;
      fill(0.176, 0.373, 0.659, 0.78);
      if (mode === 0) {
        rect(x + pad, y + pad, cellW - pad * 2, (cellH - pad * 2) * 0.48);
        rect(x + pad, y + cellH * 0.54, cellW - pad * 2, (cellH - pad * 2) * 0.38);
      } else if (mode === 1) {
        const rad = min(cellW, cellH) * 0.38;
        circle(x + cellW * 0.5, y + cellH * 0.5, rad);
      } else if (mode === 2) {
        const sub = 4;
        const bw = (cellW - pad * 2) / sub;
        for (let k = 0; k < sub; k++) {
          if (k % 2 === 0) rect(x + pad + k * bw, y + pad, bw * 0.78, cellH - pad * 2);
        }
      } else {
        rect(x + pad, y + pad, (cellW - pad * 2) * 0.5, cellH - pad * 2);
      }
    }
  }

  // Pass 2: Vermilion overprint layer shifted by modulo phase (#B3422E)
  const ox = sin(ph) * cellW * 0.14;
  const oy = cos(ph * 0.7) * cellH * 0.12;
  for (let r = 0; r < nR; r++) {
    for (let c = 0; c < nC; c++) {
      const idx = r * nC + c + 37;
      const hash = abs(sin(idx * 78.233 + 1.91) * 29143.17) % 1;
      if (hash > density * 0.85) continue;
      const x = margin + c * cellW + ox;
      const y = margin + r * cellH + oy;
      const pad = cellW * 0.12;
      const mode = (r * 3 + c) % 3;
      fill(0.702, 0.259, 0.180, 0.68);
      if (mode === 0) {
        circle(x + cellW * 0.5, y + cellH * 0.5, min(cellW, cellH) * 0.34);
      } else if (mode === 1) {
        rect(x + pad, y + cellH * 0.26, cellW - pad * 2, cellH * 0.48);
      } else {
        const stripes = 3;
        const sh = (cellH - pad * 2) / stripes;
        for (let k = 0; k < stripes; k++) {
          rect(x + pad, y + pad + k * sh, cellW - pad * 2, sh * 0.58);
        }
      }
    }
  }

  // Pass 3: Oiled charcoal & ochre key-plate blocks (#221D1A / #D8A43C)
  for (let r = 0; r < nR; r++) {
    for (let c = 0; c < nC; c++) {
      const idx = r * nC + c + 91;
      const hash = abs(sin(idx * 39.42 + 7.13) * 18421.9) % 1;
      if (hash > 0.42) continue;
      const x = margin + c * cellW;
      const y = margin + r * cellH;
      if ((r + c) % 2 === 0) {
        fill(0.133, 0.114, 0.102, 0.84);
        rect(x + cellW * 0.22, y + cellH * 0.22, cellW * 0.56, cellH * 0.16);
        rect(x + cellW * 0.22, y + cellH * 0.62, cellW * 0.56, cellH * 0.16);
      } else {
        fill(0.847, 0.643, 0.235, 0.62);
        circle(x + cellW * 0.5, y + cellH * 0.5, min(cellW, cellH) * 0.22);
      }
    }
  }

  // Corner registration crosshairs
  noFill();
  stroke(0.133, 0.114, 0.102, 0.78);
  strokeWeight(1.4);
  const corners = [
    [margin * 0.5, margin * 0.5],
    [w - margin * 0.5, margin * 0.5],
    [margin * 0.5, h - margin * 0.5],
    [w - margin * 0.5, h - margin * 0.5]
  ];
  for (let i = 0; i < 4; i++) {
    const cx = corners[i][0];
    const cy = corners[i][1];
    circle(cx, cy, 12);
    line(cx - 18, cy, cx + 18, cy);
    line(cx, cy - 18, cx, cy + 18);
  }
}