// Hypotrochoid Guilloche Rosette - Infinite Library (Sketch 2D)
param("lobes", 12, 6, 24);
param("layers", 18, 8, 28);
param("phase", 0.22, 0.0, 1.0);
param("eccentric", 0.34, 0.12, 0.55);

function draw(t) {
  // Deep Prussian slate ground (#121A24)
  background(0.071, 0.102, 0.141);
  const w = width;
  const h = height;
  const cx = w * 0.5;
  const cy = h * 0.5;
  const maxR = min(w, h) * 0.42;
  const k = floor(lobes);
  const nL = floor(layers);
  const ph = t * 0.18 + phase * TAU;

  // Subtle radial vignette disc
  noStroke();
  for (let i = 5; i >= 0; i--) {
    const u = i / 5;
    fill(0.09 + (1 - u) * 0.04, 0.12 + (1 - u) * 0.05, 0.17 + (1 - u) * 0.06, 0.32);
    circle(cx, cy, maxR * (0.35 + u * 0.72));
  }

  // Primary brass & ivory hypotrochoid guilloche family
  const segs = 260;
  for (let l = 0; l < nL; l++) {
    const u = l / max(1, nL - 1);
    const R = maxR * (0.24 + u * 0.72);
    const r = R / k;
    const d = r * (0.65 + eccentric * 2.2 * sin(u * PI + ph * 0.3));
    const twist = u * 0.9 + ph * (l % 2 === 0 ? 0.15 : -0.15);

    noFill();
    if (l % 3 === 0) {
      stroke(0.851, 0.698, 0.435, 0.72); // burnished brass
      strokeWeight(1.5);
    } else {
      stroke(0.929, 0.902, 0.839, 0.34); // archival ivory hairline
      strokeWeight(0.95);
    }

    beginShape();
    for (let i = 0; i <= segs; i++) {
      const a = (i / segs) * TAU;
      const x = (R - r) * cos(a + twist) + d * cos(((R - r) / r) * a - twist * 2.0);
      const y = (R - r) * sin(a + twist) - d * sin(((R - r) / r) * a - twist * 2.0);
      vertex(cx + x, cy + y);
    }
    endShape();
  }

  // Secondary counter-phase rosette weave
  for (let l = 0; l < 10; l++) {
    const u = l / 9;
    const R = maxR * (0.18 + u * 0.56);
    const r = R / (k + 3);
    const d = r * 1.15;
    noFill();
    stroke(0.42, 0.62, 0.74, 0.28);
    strokeWeight(1.0);
    beginShape();
    for (let i = 0; i <= segs; i++) {
      const a = (i / segs) * TAU;
      const x = (R - r) * cos(a - ph * 0.1) + d * cos(((R - r) / r) * a);
      const y = (R - r) * sin(a - ph * 0.1) - d * sin(((R - r) / r) * a);
      vertex(cx + x, cy + y);
    }
    endShape();
  }

  // Outer horological chapter ring & vernier ticks
  noFill();
  stroke(0.851, 0.698, 0.435, 0.65);
  strokeWeight(1.8);
  circle(cx, cy, maxR * 1.06);
  strokeWeight(0.9);
  circle(cx, cy, maxR * 1.10);

  const ticks = k * 8;
  for (let i = 0; i < ticks; i++) {
    const a = (i / ticks) * TAU;
    const major = i % 8 === 0;
    const r0 = maxR * (major ? 1.03 : 1.06);
    const r1 = maxR * (major ? 1.13 : 1.095);
    stroke(0.929, 0.902, 0.839, major ? 0.78 : 0.36);
    strokeWeight(major ? 1.8 : 0.9);
    line(cx + cos(a) * r0, cy + sin(a) * r0, cx + cos(a) * r1, cy + sin(a) * r1);
  }
}
