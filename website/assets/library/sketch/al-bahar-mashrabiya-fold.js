// Al Bahar Mashrabiya Fold - Infinite Library (Sketch 2D)
param("rings", 4, 2, 5);
param("aperture", 0.55, 0.15, 0.95);
param("azimuth", 0.35, -1.5, 1.5);
param("speed", 0.45, 0.0, 1.2);

function draw(t) {
  background(0.067, 0.110, 0.176);
  const w = width;
  const h = height;
  const cx = w * 0.5;
  const cy = h * 0.5;
  const cellR = min(w, h) * 0.088;
  const nRings = Math.floor(rings);

  // Subtle architectural drafting horizon & solar-azimuth arc
  noFill();
  strokeWeight(1.2);
  stroke(0.145, 0.306, 0.478, 0.48);
  circle(cx, cy, min(w, h) * 0.88);
  for (let k = 0; k < 24; k++) {
    const a = (k / 24) * TAU;
    const r0 = min(w, h) * 0.43;
    const r1 = min(w, h) * 0.45;
    line(cx + cos(a) * r0, cy + sin(a) * r0, cx + cos(a) * r1, cy + sin(a) * r1);
  }

  // Hexagonal axial grid of kinetic origami mashrabiya cells
  for (let q = -nRings; q <= nRings; q++) {
    for (let r = -nRings; r <= nRings; r++) {
      if (abs(q + r) > nRings) continue;
      const hx = cx + cellR * 1.76 * (q + r * 0.5);
      const hy = cy + cellR * 1.52 * r;
      const distNorm = sqrt((hx - cx) * (hx - cx) + (hy - cy) * (hy - cy)) / (min(w, h) * 0.44);
      const wave = 0.5 + 0.5 * sin(distNorm * 4.2 - t * speed + azimuth * (hx - cx) / w);
      const rawOpen = aperture * (0.35 + 0.65 * wave);
      const openAmt = min(0.92, max(0.12, rawOpen));

      // Recessed cobalt shadow cavity
      fill(0.045, 0.078, 0.130, 0.96);
      stroke(0.180, 0.360, 0.540, 0.72);
      strokeWeight(1.5);
      beginShape();
      for (let s = 0; s < 6; s++) {
        const a = (s / 6) * TAU + PI / 6;
        vertex(hx + cos(a) * cellR * 0.94, hy + sin(a) * cellR * 0.94);
      }
      endShape(CLOSE);

      // Six articulated PTFE/sandstone triangular origami petals
      for (let s = 0; s < 6; s++) {
        const a0 = (s / 6) * TAU + PI / 6;
        const a1 = ((s + 1) / 6) * TAU + PI / 6;
        const amid = (a0 + a1) * 0.5;
        const p0x = hx + cos(a0) * cellR * 0.90;
        const p0y = hy + sin(a0) * cellR * 0.90;
        const p1x = hx + cos(a1) * cellR * 0.90;
        const p1y = hy + sin(a1) * cellR * 0.90;
        const tipR = cellR * (0.14 + 0.66 * openAmt);
        const tx = hx + cos(amid) * tipR;
        const ty = hy + sin(amid) * tipR;

        // Facet shade alternates with solar azimuth
        const lit = 0.68 + 0.28 * cos(amid - azimuth - 0.8);
        fill(0.898 * lit, 0.827 * lit, 0.702 * lit, 0.95);
        stroke(0.784, 0.608, 0.329, 0.85);
        strokeWeight(1.1);
        triangle(p0x, p0y, p1x, p1y, tx, ty);

        // Hinge pin at petal apex
        fill(0.784, 0.608, 0.329, 0.95);
        noStroke();
        circle(tx, ty, 3.2);
      }
    }
  }
}
