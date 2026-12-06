// Photoelastic Polariscope Stress - Infinite Library (Sketch 2D)
param("stress", 5.2, 2.0, 9.0);
param("angle", 0.28, -0.8, 0.8);
param("fringe", 1.15, 0.5, 2.0);
param("sweep", 0.22, 0.0, 0.8);

function draw(t) {
  background(0.020, 0.024, 0.039);
  const w = width;
  const h = height;
  const cx = w * 0.5;
  const cy = h * 0.5;
  const S = min(w, h) * 0.56;
  const rot = angle + sin(t * sweep) * 0.08;
  const cr = cos(rot);
  const sr = sin(rot);

  // Outer polariscope analyzer ring
  noFill();
  strokeWeight(1.5);
  stroke(0.24, 0.30, 0.42, 0.55);
  circle(cx, cy, min(w, h) * 0.88);
  for (let d = 0; d < 72; d++) {
    const a = (d / 72) * TAU;
    const maj = (d % 6) === 0;
    const r0 = min(w, h) * (maj ? 0.415 : 0.428);
    const r1 = min(w, h) * 0.445;
    strokeWeight(maj ? 2.0 : 1.0);
    stroke(0.45, 0.54, 0.68, maj ? 0.72 : 0.38);
    line(cx + cos(a) * r0, cy + sin(a) * r0, cx + cos(a) * r1, cy + sin(a) * r1);
  }

  // Four edge-pin load singularities in plate local coordinates
  const pins = [
    [-0.44, -0.18],
    [0.44, 0.18],
    [-0.18, 0.44],
    [0.18, -0.44]
  ];

  // Sample photoelastic isochromatic fringes inside the tilted square plate
  const step = 12;
  const half = S * 0.5;
  noStroke();
  for (let py = -half; py < half; py += step) {
    for (let px = -half; px < half; px += step) {
      const u = px / half;
      const v = py / half;
      let sxx = 0.0;
      let syy = 0.0;
      let sxy = 0.0;
      for (let k = 0; k < 4; k++) {
        const dx = u - pins[k][0];
        const dy = v - pins[k][1];
        const r2 = dx * dx + dy * dy + 0.018;
        const inv = 1.0 / r2;
        sxx += (dx * dx - dy * dy) * inv;
        syy += (dy * dy - dx * dx) * inv;
        sxy += 2.0 * dx * dy * inv;
      }
      const diff = (sxx - syy) * 0.5;
      const tauMax = sqrt(diff * diff + sxy * sxy);
      const delta = tauMax * stress * fringe + t * sweep * 1.4;
      const isoclinic = abs(sin(2.0 * atan2(sxy, diff) + rot));
      const isoMask = 0.25 + 0.75 * pow(isoclinic, 0.65);

      // Spectral optical path-difference palette
      const r = (0.5 + 0.5 * cos(delta + 0.0)) * isoMask;
      const g = (0.5 + 0.5 * cos(delta - 2.094)) * isoMask;
      const b = (0.5 + 0.5 * cos(delta - 4.188)) * isoMask;
      const edgeVal = max(abs(u), abs(v));
      const tEdge = min(1.0, max(0.0, (edgeVal - 1.02) / (0.88 - 1.02)));
      const edgeFade = tEdge * tEdge * (3.0 - 2.0 * tEdge);

      const wx = cx + px * cr - py * sr;
      const wy = cy + px * sr + py * cr;
      fill(r * edgeFade, g * edgeFade, b * edgeFade, 0.94);
      rect(wx - step * 0.55, wy - step * 0.55, step * 1.15, step * 1.15);
    }
  }

  // Crisp chamfered acrylic specimen outline & brass loading pins
  noFill();
  strokeWeight(2.2);
  stroke(0.76, 0.84, 0.94, 0.82);
  beginShape();
  const corners = [[-half, -half], [half, -half], [half, half], [-half, half]];
  for (let i = 0; i < 4; i++) {
    const x = corners[i][0];
    const y = corners[i][1];
    vertex(cx + x * cr - y * sr, cy + x * sr + y * cr);
  }
  endShape(CLOSE);

  for (let k = 0; k < 4; k++) {
    const lx = pins[k][0] * half;
    const ly = pins[k][1] * half;
    const wx = cx + lx * cr - ly * sr;
    const wy = cy + lx * sr + ly * cr;
    fill(0.85, 0.68, 0.34, 0.95);
    stroke(0.10, 0.12, 0.16, 0.95);
    strokeWeight(1.8);
    circle(wx, wy, 15);
  }
}
