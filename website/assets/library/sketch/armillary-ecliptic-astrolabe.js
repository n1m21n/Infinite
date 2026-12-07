// Armillary Ecliptic Astrolabe - Infinite Library (Sketch 2D)
param("rings", 7, 4, 11);
param("obliquity", 0.41, 0.15, 0.65);
param("ticks", 72, 36, 120);
param("precession", 0.20, 0.0, 0.6);

function draw(t) {
  const w = width;
  const h = height;
  // Deep astronomical midnight slate (#0C0F14)
  background(0.047, 0.059, 0.078);

  const cx = w * 0.5;
  const cy = h * 0.5;
  const R = min(w, h) * 0.39;

  // Fine stereographic polar coordinate grid
  noFill();
  strokeWeight(0.8);
  stroke(0.32, 0.38, 0.48, 0.28);
  for (let i = 1; i <= 6; i++) {
    circle(cx, cy, R * (i / 6.0));
  }
  for (let a = 0; a < 12; a++) {
    const ang = (a * TAU) / 12;
    line(cx + cos(ang) * R * 0.18, cy + sin(ang) * R * 0.18,
         cx + cos(ang) * R * 1.12, cy + sin(ang) * R * 1.12);
  }

  // Outer graduated brass azimuth bezel
  strokeWeight(3.0);
  stroke(0.83, 0.70, 0.42, 0.92);
  circle(cx, cy, R * 1.04);
  strokeWeight(1.2);
  stroke(0.96, 0.94, 0.89, 0.65);
  circle(cx, cy, R * 0.97);

  // Degree tick marks around outer ring
  const nTicks = Math.floor(ticks);
  for (let i = 0; i < nTicks; i++) {
    const a = (i * TAU) / nTicks + t * precession * 0.1;
    const major = (i % 6 === 0);
    const r0 = R * (major ? 0.93 : 0.97);
    const r1 = R * 1.04;
    strokeWeight(major ? 2.0 : 0.9);
    stroke(major ? 0.96 : 0.78, major ? 0.92 : 0.66, major ? 0.84 : 0.40, major ? 0.92 : 0.65);
    line(cx + cos(a) * r0, cy + sin(a) * r0, cx + cos(a) * r1, cy + sin(a) * r1);
  }

  // Nested tilted ecliptic & meridian ellipses
  const nRings = Math.floor(rings);
  for (let r = 0; r < nRings; r++) {
    const u = r / max(1, nRings - 1);
    const rx = R * (0.90 - u * 0.46);
    const ry = rx * (0.28 + 0.58 * abs(cos(u * 2.2 + t * precession + obliquity)));
    const tilt = obliquity * sin(r * 1.1 + t * precession * 0.7) + r * 0.38;

    push();
    translate(cx, cy);
    rotate(tilt);

    // Brass ring shadow + bright edge
    strokeWeight(4.5 - u * 1.8);
    stroke(0.55, 0.45, 0.26, 0.55);
    ellipse(0, 0, rx * 2.0, ry * 2.0);

    strokeWeight(1.6);
    stroke(0.88, 0.76, 0.48, 0.92);
    ellipse(0, 0, rx * 2.0, ry * 2.0);

    // Graduated ticks on ecliptic band
    if (r % 2 === 0) {
      for (let k = 0; k < 24; k++) {
        const ka = (k * TAU) / 24;
        const px = cos(ka) * rx;
        const py = sin(ka) * ry;
        strokeWeight(1.2);
        stroke(0.96, 0.94, 0.89, 0.75);
        line(px * 0.95, py * 0.95, px * 1.03, py * 1.03);
      }
    }
    pop();
  }

  // Central celestial globe & alidade pointer rule
  noStroke();
  fill(0.18, 0.23, 0.30, 0.95);
  circle(cx, cy, R * 0.22);
  noFill();
  strokeWeight(1.5);
  stroke(0.88, 0.76, 0.48, 0.95);
  circle(cx, cy, R * 0.22);

  // Rotating alidade sight rule
  const ruleA = t * precession * 0.6 - 0.52;
  strokeWeight(2.4);
  stroke(0.96, 0.94, 0.89, 0.88);
  line(cx - cos(ruleA) * R * 0.92, cy - sin(ruleA) * R * 0.92,
       cx + cos(ruleA) * R * 0.92, cy + sin(ruleA) * R * 0.92);

  // Orbital planet nodes along the rule
  noStroke();
  for (let p = -1; p <= 1; p += 2) {
    const px = cx + cos(ruleA) * R * 0.58 * p;
    const py = cy + sin(ruleA) * R * 0.58 * p;
    fill(0.85, 0.68, 0.36, 0.96);
    circle(px, py, R * 0.042);
    fill(0.96, 0.94, 0.89, 0.95);
    circle(px, py, R * 0.016);
  }
}
