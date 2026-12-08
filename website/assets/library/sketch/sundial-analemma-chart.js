// Sundial Analemma Chart - Infinite Library (Sketch 2D)
param("obliquity", 0.409, 0.2, 0.6);
param("hours", 12, 6, 18);
param("drift", 0.35, 0.0, 1.0);
param("rings", 6, 3, 10);

function draw(t) {
  const w = width;
  const h = height;
  // Deep engraved slate obsidian (#12141A)
  background(0.071, 0.078, 0.102);

  const cx = w * 0.5;
  const cy = h * 0.52;
  const R = min(w, h) * 0.43;

  // Engraved brass astrolabe dial plate rim
  fill(0.115, 0.105, 0.088);
  stroke(0.82, 0.68, 0.38, 0.85);
  strokeWeight(3.0);
  ellipse(cx, cy, R * 2.08, R * 2.08);

  // Fine vernier degree ring & concentric declination circles
  const nRings = Math.floor(rings);
  noFill();
  for (let i = 1; i <= nRings; i++) {
    const r = R * (i / nRings);
    stroke(0.84, 0.70, 0.40, i === nRings ? 0.78 : 0.30);
    strokeWeight(i === nRings ? 2.2 : 1.3);
    ellipse(cx, cy, r * 2.0, r * 2.0);
  }

  // Outer engraved degree ticks (72 subdivisions)
  for (let i = 0; i < 72; i++) {
    const a = (i * TAU) / 72.0;
    const major = i % 6 === 0;
    const r0 = R * (major ? 0.90 : 0.95);
    const r1 = R * 1.02;
    stroke(0.90, 0.78, 0.48, major ? 0.92 : 0.48);
    strokeWeight(major ? 2.2 : 1.2);
    line(cx + cos(a) * r0, cy + sin(a) * r0, cx + cos(a) * r1, cy + sin(a) * r1);
  }

  // Gnomonic hour-line radials
  const nH = Math.floor(hours);
  for (let i = 0; i < nH; i++) {
    const a = -PI * 0.92 + (i / max(1, nH - 1)) * PI * 0.84;
    stroke(0.70, 0.56, 0.32, 0.56);
    strokeWeight(1.6);
    line(cx, cy + R * 0.22, cx + cos(a) * R * 0.96, cy + sin(a) * R * 0.96);
  }

  // Hyperbolic solstice & equinox declination arcs
  for (let d = -2; d <= 2; d++) {
    beginShape();
    noFill();
    stroke(d === 0 ? 0.93 : 0.72, d === 0 ? 0.80 : 0.58, d === 0 ? 0.50 : 0.34, d === 0 ? 0.85 : 0.50);
    strokeWeight(d === 0 ? 2.4 : 1.5);
    for (let k = -24; k <= 24; k++) {
      const u = k / 24.0;
      const x = cx + u * R * 0.88;
      const bend = d * 0.16 * R * (1.0 + 0.45 * u * u);
      const y = cy - R * 0.14 + bend;
      vertex(x, y);
    }
    endShape();
  }

  // Primary figure-eight solar analemma curve (Equation of Time vs Declination)
  const pts = 96;
  noFill();
  stroke(0.91, 0.80, 0.54, 0.94);
  strokeWeight(2.8);
  beginShape();
  for (let i = 0; i <= pts; i++) {
    const u = (i / pts) * TAU;
    const eqTime = -7.655 * sin(u) + 9.873 * sin(2.0 * u + 3.588);
    const decl = obliquity * sin(u - 0.18);
    const ax = cx + eqTime * (R * 0.022);
    const ay = cy - decl * (R * 1.48);
    vertex(ax, ay);
  }
  endShape();

  // 12 seasonal zodiac / month nodes along the analemma
  for (let m = 0; m < 12; m++) {
    const u = (m / 12.0) * TAU + t * 0.08 * drift;
    const eqTime = -7.655 * sin(u) + 9.873 * sin(2.0 * u + 3.588);
    const decl = obliquity * sin(u - 0.18);
    const ax = cx + eqTime * (R * 0.022);
    const ay = cy - decl * (R * 1.48);
    fill(0.067, 0.071, 0.086);
    stroke(0.91, 0.80, 0.54, 0.95);
    strokeWeight(2.0);
    ellipse(ax, ay, 13, 13);
  }

  // Animated solar transit bead & gnomon shadow vector
  const sunU = (t * 0.32 * drift) % TAU;
  const sEq = -7.655 * sin(sunU) + 9.873 * sin(2.0 * sunU + 3.588);
  const sDec = obliquity * sin(sunU - 0.18);
  const sx = cx + sEq * (R * 0.022);
  const sy = cy - sDec * (R * 1.48);

  stroke(0.95, 0.52, 0.24, 0.78);
  strokeWeight(1.6);
  line(cx, cy + R * 0.22, sx, sy);

  fill(0.98, 0.78, 0.36);
  noStroke();
  ellipse(sx, sy, 18, 18);

  // Brass gnomon pivot boss
  fill(0.788, 0.643, 0.361);
  stroke(0.067, 0.071, 0.086);
  strokeWeight(2.0);
  ellipse(cx, cy + R * 0.22, 16, 16);
}
