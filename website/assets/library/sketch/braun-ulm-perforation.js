// Braun Ulm Perforation - Infinite Library (Sketch 2D)
param("rings", 11, 6, 16);
param("density", 0.75, 0.4, 1.0);
param("sweep", 0.35, 0.0, 1.0);
param("dial", 0.65, 0.2, 1.0);

function draw(t) {
  // Warm Dieter Rams parchment ground (#EFECE4)
  background(0.937, 0.925, 0.894);
  const w = width;
  const h = height;
  const pad = w * 0.075;
  const inner = w - pad * 2;

  // Matte walnut / anodized frame rule (#8B6239)
  noFill();
  stroke(0.545, 0.384, 0.224, 0.85);
  strokeWeight(2.2);
  rect(pad, pad, inner, inner);

  // Inner charcoal hairline sub-grid (Ulm 8x8 modular division)
  stroke(0.133, 0.145, 0.165, 0.16);
  strokeWeight(1.0);
  const cell = inner / 8;
  for (let i = 1; i < 8; i++) {
    line(pad + i * cell, pad, pad + i * cell, h - pad);
    line(pad, pad + i * cell, w - pad, pad + i * cell);
  }

  // Upper-left perforated speaker grille block (6x6 cells)
  const gx0 = pad + cell * 0.45;
  const gy0 = pad + cell * 0.45;
  const gw = cell * 4.6;
  const gh = cell * 4.6;

  // Recessed anodized plate
  fill(0.882, 0.867, 0.827);
  stroke(0.133, 0.145, 0.165, 0.45);
  strokeWeight(1.5);
  rect(gx0 - 12, gy0 - 12, gw + 24, gh + 24);

  // Concentric + orthogonal perforated speaker holes
  const cols = floor(15 * density + 5);
  const step = gw / cols;
  noStroke();
  for (let iy = 0; iy <= cols; iy++) {
    for (let ix = 0; ix <= cols; ix++) {
      const px = gx0 + ix * step;
      const py = gy0 + iy * step;
      const dx = (px - (gx0 + gw * 0.5)) / (gw * 0.5);
      const dy = (py - (gy0 + gh * 0.5)) / (gh * 0.5);
      const r = sqrt(dx * dx + dy * dy);
      if (r > 1.02) continue;
      const pulse = 0.82 + 0.18 * sin(r * rings - t * 1.4 * sweep);
      const holeR = step * 0.31 * (1.0 - 0.32 * r * r) * pulse;
      fill(0.133, 0.145, 0.165, 0.94);
      circle(px, py, holeR * 2.0);
    }
  }

  // Lower-right precision Vernier tuning dial
  const cx = pad + cell * 5.85;
  const cy = pad + cell * 5.85;
  const dialR = cell * 1.55;

  // Dial shadow & outer ring
  noStroke();
  fill(0.133, 0.145, 0.165, 0.12);
  circle(cx + 6, cy + 8, dialR * 2.15);

  fill(0.133, 0.145, 0.165);
  stroke(0.545, 0.384, 0.224, 0.9);
  strokeWeight(2.0);
  circle(cx, cy, dialR * 2.0);

  // Inner brushed aluminum cap
  fill(0.89, 0.88, 0.85);
  noStroke();
  circle(cx, cy, dialR * 1.24);

  // Calibration tick marks around dial
  const ticks = 48;
  for (let i = 0; i < ticks; i++) {
    const a = (i / ticks) * TAU - PI / 2;
    const major = (i % 4 === 0);
    const r0 = dialR * (major ? 1.08 : 1.09);
    const r1 = dialR * (major ? 1.24 : 1.17);
    stroke(0.133, 0.145, 0.165, major ? 0.9 : 0.45);
    strokeWeight(major ? 2.0 : 1.0);
    line(cx + cos(a) * r0, cy + sin(a) * r0, cx + cos(a) * r1, cy + sin(a) * r1);
  }

  // Dieter Rams vermilion indicator needle (#D94E28)
  const ang = -PI * 0.72 + sin(t * 0.65 * sweep) * 0.85 * dial;
  stroke(0.851, 0.306, 0.157);
  strokeWeight(4.2);
  line(cx, cy, cx + cos(ang) * dialR * 0.92, cy + sin(ang) * dialR * 0.92);
  noStroke();
  fill(0.851, 0.306, 0.157);
  circle(cx, cy, 14);

  // Secondary frequency slider bar on right flank
  const sx = pad + cell * 6.95;
  const sy = pad + cell * 0.55;
  const sh = cell * 3.1;
  fill(0.133, 0.145, 0.165, 0.88);
  rect(sx, sy, 10, sh);
  for (let k = 0; k <= 10; k++) {
    const ty = sy + (k / 10) * sh;
    stroke(0.133, 0.145, 0.165, k % 5 === 0 ? 0.85 : 0.4);
    strokeWeight(k % 5 === 0 ? 1.8 : 1.0);
    line(sx - 16, ty, sx - 4, ty);
  }
  const knobY = sy + (0.38 + 0.28 * sin(t * 0.9 * sweep)) * sh;
  noStroke();
  fill(0.851, 0.306, 0.157);
  rect(sx - 12, knobY - 7, 34, 14);

  // Fine registration crosshairs in corners
  stroke(0.133, 0.145, 0.165, 0.5);
  strokeWeight(1.2);
  const mk = 10;
  for (const [rx, ry] of [[pad - 18, pad - 18], [w - pad + 18, pad - 18], [pad - 18, h - pad + 18], [w - pad + 18, h - pad + 18]]) {
    line(rx - mk, ry, rx + mk, ry);
    line(rx, ry - mk, rx, ry + mk);
  }
}
