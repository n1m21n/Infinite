// Kuba Raffia Velvet - Infinite Library (Sketch 2D)
param("cells", 6, 4, 10);
param("fringe", 0.65, 0.0, 1.0);
param("weave", 0.72, 0.1, 1.0);
param("sway", 0.18, 0.0, 0.6);

function draw(t) {
  // Deep scorched-earth ground (#1A1410)
  background(0.102, 0.078, 0.063);
  const w = width;
  const h = height;
  const pad = w * 0.095;
  const innerW = w - pad * 2;
  const innerH = h - pad * 2;
  const cw = innerW / cells;
  const ch = innerH / cells;

  // Frayed raffia selvedge fringe along top and bottom borders
  if (fringe > 0.05) {
    strokeWeight(1.2);
    const nStrands = 120;
    for (let i = 0; i < nStrands; i++) {
      const u = i / (nStrands - 1);
      const bx = pad + u * innerW;
      const flutter = sin(t * sway * 2.0 + i * 0.73) * 4.5 * fringe;
      const len = (14 + ((i * 37) % 26)) * fringe;
      stroke(0.851, 0.667, 0.408, 0.42);
      line(bx, pad, bx + flutter, pad - len);
      line(bx, h - pad, bx - flutter, h - pad + len);
    }
  }

  // Subtle woven raffia base cloth bands
  noStroke();
  for (let r = 0; r < cells; r++) {
    for (let c = 0; c < cells; c++) {
      const x = pad + c * cw;
      const y = pad + r * ch;
      const parity = (r + c) % 2;
      if (parity === 0) {
        fill(0.24, 0.16, 0.10, 0.85);
      } else {
        fill(0.15, 0.10, 0.07, 0.90);
      }
      rect(x, y, cw + 0.5, ch + 0.5);
    }
  }

  // Fine warp and weft fiber grid
  strokeWeight(0.75);
  const fiberStep = 9;
  for (let x = pad; x <= w - pad; x += fiberStep) {
    stroke(0.851, 0.667, 0.408, 0.11 * weave);
    line(x, pad, x, h - pad);
  }
  for (let y = pad; y <= h - pad; y += fiberStep) {
    stroke(0.937, 0.886, 0.776, 0.09 * weave);
    line(pad, y, w - pad, y);
  }

  // Interlocking Shoowa diamond lozenges & stepped herringbone motifs
  for (let r = 0; r < cells; r++) {
    for (let c = 0; c < cells; c++) {
      const cx = pad + (c + 0.5) * cw;
      const cy = pad + (r + 0.5) * ch;
      const mode = (r * 3 + c * 5) % 4;
      const pulse = 1.0 + 0.03 * sin(t * sway * 2.5 + r + c);
      const rx = cw * 0.42 * pulse;
      const ry = ch * 0.42 * pulse;

      // Outer stepped diamond frame
      noFill();
      strokeWeight(2.2);
      stroke(0.851, 0.667, 0.408, 0.90);
      beginShape();
      vertex(cx, cy - ry);
      vertex(cx + rx, cy);
      vertex(cx, cy + ry);
      vertex(cx - rx, cy);
      vertex(cx, cy - ry);
      endShape();

      // Inner cut-pile fill & counter-chevron
      if (mode === 0 || mode === 2) {
        fill(0.431, 0.271, 0.169, 0.88);
        noStroke();
        beginShape();
        vertex(cx, cy - ry * 0.62);
        vertex(cx + rx * 0.62, cy);
        vertex(cx, cy + ry * 0.62);
        vertex(cx - rx * 0.62, cy);
        endShape();

        // Cream embroidery center eye
        stroke(0.937, 0.886, 0.776, 0.85);
        strokeWeight(1.5);
        noFill();
        beginShape();
        vertex(cx, cy - ry * 0.28);
        vertex(cx + rx * 0.28, cy);
        vertex(cx, cy + ry * 0.28);
        vertex(cx - rx * 0.28, cy);
        vertex(cx, cy - ry * 0.28);
        endShape();
      } else {
        // Stepped herringbone diagonal ribs
        strokeWeight(1.6);
        stroke(0.937, 0.886, 0.776, 0.72);
        for (let k = -2; k <= 2; k++) {
          const off = k * (rx * 0.22);
          line(cx - rx * 0.45, cy + off, cx, cy + off - ry * 0.22);
          line(cx, cy + off - ry * 0.22, cx + rx * 0.45, cy + off);
        }
      }

      // Corner stitch ticks
      strokeWeight(1.2);
      stroke(0.851, 0.667, 0.408, 0.55);
      const tLen = cw * 0.11;
      line(cx - cw * 0.46, cy - ch * 0.46, cx - cw * 0.46 + tLen, cy - ch * 0.46);
      line(cx + cw * 0.46, cy + ch * 0.46, cx + cw * 0.46 - tLen, cy + ch * 0.46);
    }
  }

  // Outer double selvedge border
  noFill();
  strokeWeight(2.5);
  stroke(0.851, 0.667, 0.408, 0.85);
  rect(pad, pad, innerW, innerH);
  strokeWeight(1.0);
  stroke(0.937, 0.886, 0.776, 0.45);
  rect(pad - 6, pad - 6, innerW + 12, innerH + 12);
}
