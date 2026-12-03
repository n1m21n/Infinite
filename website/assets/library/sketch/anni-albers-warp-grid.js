// Anni Albers Warp Grid - Infinite Library (Sketch 2D)
param("bands", 10, 6, 16);
param("twill", 0.55, 0.0, 1.0);
param("tension", 0.7, 0.2, 1.0);
param("drift", 0.3, 0.0, 1.0);

function draw(t) {
  // Unbleached linen ground (#EDE6D6)
  background(0.929, 0.902, 0.839);
  const w = width;
  const h = height;
  const pad = w * 0.085;
  const innerW = w - pad * 2;
  const innerH = h - pad * 2;

  const indigo = [0.137, 0.200, 0.259];     // #233342
  const terracotta = [0.761, 0.369, 0.227]; // #C25E3A
  const charcoal = [0.098, 0.094, 0.086];   // #191816
  const ochre = [0.804, 0.620, 0.302];      // #CD9E4D
  const linen = [0.929, 0.902, 0.839];      // #EDE6D6

  // Fine vertical warp threads across the loom bed
  const warpCount = 96;
  const warpDx = innerW / warpCount;
  for (let i = 0; i <= warpCount; i++) {
    const x = pad + i * warpDx;
    stroke(0.098, 0.094, 0.086, (i % 4 === 0 ? 0.22 : 0.10) * tension);
    strokeWeight(i % 4 === 0 ? 1.3 : 0.8);
    line(x, pad - 14, x, h - pad + 14);
  }

  // Rhythmic Bauhaus weft bands & stepped twill blocks
  const nRows = floor(bands);
  const nCols = floor(bands);
  const cw = innerW / nCols;
  const ch = innerH / nRows;

  for (let r = 0; r < nRows; r++) {
    for (let c = 0; c < nCols; c++) {
      const x = pad + c * cw;
      const y = pad + r * ch;
      const sel = (r * 3 + c * 5 + floor(sin(r * 1.7 + c * 0.9) * 2 + 2)) % 7;
      const phase = 0.5 + 0.5 * sin(t * 0.6 * drift + r * 0.5 + c * 0.4);

      if (sel === 0 || sel === 3) {
        // Horizontal weft bars (indigo & linen)
        const bars = 5;
        const bh = ch / (bars * 2);
        noStroke();
        for (let b = 0; b < bars; b++) {
          fill(indigo[0], indigo[1], indigo[2], 0.92);
          rect(x + 2, y + b * bh * 2 + 1, cw - 4, bh * 1.15);
        }
      } else if (sel === 1 || sel === 5) {
        // Stepped twill diagonal (terracotta & ochre)
        const steps = 4;
        const sw = cw / steps;
        const sh = ch / steps;
        noStroke();
        for (let s = 0; s < steps; s++) {
          const col = (s + r) % 2 === 0 ? terracotta : ochre;
          fill(col[0], col[1], col[2], 0.92);
          rect(x + s * sw + 1, y + s * sh + 1, sw - 2, sh - 2);
          if (twill > 0.35) {
            fill(charcoal[0], charcoal[1], charcoal[2], 0.82);
            rect(x + (steps - 1 - s) * sw + 2, y + s * sh + 2, sw * 0.42, sh * 0.42);
          }
        }
      } else if (sel === 2) {
        // Solid charcoal shuttle block with fine linen weft slits
        noStroke();
        fill(charcoal[0], charcoal[1], charcoal[2], 0.94);
        rect(x + 2, y + 2, cw - 4, ch - 4);
        fill(linen[0], linen[1], linen[2], 0.85);
        const slits = 3;
        for (let k = 0; k < slits; k++) {
          const sy = y + ch * (0.22 + k * 0.26);
          rect(x + 8, sy, (cw - 16) * (0.45 + 0.4 * phase), 3.0);
        }
      } else if (sel === 4) {
        // Double terracotta weave
        noStroke();
        fill(terracotta[0], terracotta[1], terracotta[2], 0.9);
        rect(x + 3, y + 3, cw - 6, ch * 0.45);
        fill(indigo[0], indigo[1], indigo[2], 0.88);
        rect(x + 3, y + ch * 0.52, cw - 6, ch * 0.42);
      } else {
        // Open linen breather cell with single ochre cross-thread
        stroke(ochre[0], ochre[1], ochre[2], 0.85);
        strokeWeight(2.2);
        line(x + 4, y + ch * 0.5, x + cw - 4, y + ch * 0.5);
      }
    }
  }

  // Outer selvage border
  noFill();
  stroke(charcoal[0], charcoal[1], charcoal[2], 0.88);
  strokeWeight(2.6);
  rect(pad - 6, pad - 6, innerW + 12, innerH + 12);
}
