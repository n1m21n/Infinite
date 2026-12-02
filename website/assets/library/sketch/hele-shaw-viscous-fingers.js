// Hele-Shaw Viscous Fingers - Infinite Library (Sketch 2D)
param("fingers", 11, 6, 18);
param("branching", 0.55, 0.15, 0.95);
param("isobars", 16, 8, 24);
param("drift", 0.24, 0.0, 0.8);

function draw(t) {
  // Deep charcoal slate ground (#14171C)
  background(0.078, 0.090, 0.110);
  const w = width;
  const h = height;
  const cx = w * 0.5;
  const cy = h * 0.5;
  const maxR = min(w, h) * 0.43;
  const nf = floor(fingers);
  const nIso = floor(isobars);
  const ph = t * drift;
  const segs = 280;

  // Background cell plate ring
  noFill();
  stroke(0.42, 0.56, 0.61, 0.28);
  strokeWeight(1.5);
  circle(cx, cy, maxR * 1.04);

  // Nested Saffman-Taylor pressure isobar fronts
  for (let lv = nIso - 1; lv >= 0; lv--) {
    const u = lv / max(1, nIso - 1);
    const baseR = maxR * (0.14 + u * 0.84);
    const growth = pow(u, 1.35);

    noStroke();
    if (lv % 2 === 0) {
      fill(0.14 + (1 - u) * 0.16, 0.19 + (1 - u) * 0.22, 0.24 + (1 - u) * 0.25, 0.55);
    } else {
      fill(0.10 + (1 - u) * 0.12, 0.13 + (1 - u) * 0.16, 0.17 + (1 - u) * 0.20, 0.55);
    }

    beginShape();
    for (let i = 0; i <= segs; i++) {
      const a = (i / segs) * TAU;
      const primary = sin(a * nf + ph * 0.6 + sin(a * 3.0) * 0.5);
      const tipSplit = cos(a * nf * 2.0 - ph * 0.9 + u * 2.2) * branching * 0.55;
      const micro = sin(a * nf * 4.0 + u * 5.0) * branching * 0.22;
      const r = baseR * (1.0 + growth * (0.24 * primary + 0.16 * tipSplit + 0.08 * micro));
      vertex(cx + cos(a) * r, cy + sin(a) * r);
    }
    endShape();

    // Meniscus contour stroke
    noFill();
    if (lv === nIso - 1 || lv % 4 === 0) {
      stroke(0.851, 0.659, 0.424, lv === nIso - 1 ? 0.85 : 0.42); // amber meniscus
      strokeWeight(lv === nIso - 1 ? 2.1 : 1.1);
    } else {
      stroke(0.718, 0.737, 0.753, 0.30); // silver-graphite
      strokeWeight(0.85);
    }
    beginShape();
    for (let i = 0; i <= segs; i++) {
      const a = (i / segs) * TAU;
      const primary = sin(a * nf + ph * 0.6 + sin(a * 3.0) * 0.5);
      const tipSplit = cos(a * nf * 2.0 - ph * 0.9 + u * 2.2) * branching * 0.55;
      const micro = sin(a * nf * 4.0 + u * 5.0) * branching * 0.22;
      const r = baseR * (1.0 + growth * (0.24 * primary + 0.16 * tipSplit + 0.08 * micro));
      vertex(cx + cos(a) * r, cy + sin(a) * r);
    }
    endShape();
  }

  // Central injection port & radial flow vectors
  noStroke();
  fill(0.851, 0.659, 0.424, 0.85);
  circle(cx, cy, maxR * 0.045);
  noFill();
  stroke(0.718, 0.737, 0.753, 0.35);
  strokeWeight(1.0);
  for (let i = 0; i < nf; i++) {
    const a = (i / nf) * TAU;
    line(cx + cos(a) * maxR * 0.06, cy + sin(a) * maxR * 0.06, cx + cos(a) * maxR * 0.22, cy + sin(a) * maxR * 0.22);
  }
}
