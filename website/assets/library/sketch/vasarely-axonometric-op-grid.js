// Vasarely Axonometric Op Grid - Infinite Library (Sketch 2D)
param("grid_n", 9, 5, 13);
param("bulge", 0.42, 0.1, 0.8);
param("pulse", 0.25, 0.0, 0.8);

function warpPt(nx, ny, t) {
  const r = sqrt(nx * nx + ny * ny);
  const b = bulge * (1.0 + 0.18 * sin(t * pulse * 2.0));
  const scale = 1.0 + b * exp(-r * r * 2.4);
  return [nx * scale, ny * scale, r];
}

function draw(t) {
  // Deep obsidian void (#111114)
  background(0.067, 0.067, 0.078);
  const w = width;
  const h = height;
  const cx = w * 0.5;
  const cy = h * 0.5;
  const n = floor(grid_n);
  const rad = w * 0.41;

  // Subtle radial drafting rings in background
  noFill();
  stroke(0.957, 0.937, 0.902, 0.08);
  strokeWeight(1.0);
  for (let k = 1; k <= 5; k++) {
    circle(cx, cy, rad * 0.42 * k);
  }

  // Isometric cube lattice with hyperbolic radial bulge
  for (let j = -n; j < n; j++) {
    for (let i = -n; i < n; i++) {
      // Hexagonal / isometric grid coordinates
      const u = (i + 0.5 * (j & 1)) / n;
      const v = (j * 0.866) / n;
      if (u * u + v * v > 0.92) continue;

      const sz = 0.88 / n;
      const pts = [];
      for (let a = 0; a < 6; a++) {
        const ang = a * 1.0471975 + 0.5235987;
        const px = u + cos(ang) * sz * 0.56;
        const py = v + sin(ang) * sz * 0.56;
        const wp = warpPt(px, py, t);
        pts.push([cx + wp[0] * rad, cy + wp[1] * rad, wp[2]]);
      }
      const wc = warpPt(u, v, t);
      const cc = [cx + wc[0] * rad, cy + wc[1] * rad];
      const distFactor = min(1.0, max(0.15, 1.0 - wc[2] * 0.85));

      // 3 cube faces per hexagon
      const phase = sin(wc[2] * 5.0 - t * pulse * 1.5);
      stroke(0.067, 0.067, 0.078, 0.85);
      strokeWeight(1.5);

      // Top face (warm ivory #F4EFE6)
      fill(0.957 * distFactor, 0.937 * distFactor, 0.902 * distFactor);
      quad(cc[0], cc[1], pts[4][0], pts[4][1], pts[5][0], pts[5][1], pts[0][0], pts[0][1]);

      // Left face (cobalt #1E4B8A -> luminous azure near center)
      const cL = 0.12 + 0.25 * (0.5 + 0.5 * phase);
      fill(0.118 + cL * 0.3, 0.294 + cL * 0.45, 0.541 + cL * 0.35);
      quad(cc[0], cc[1], pts[2][0], pts[2][1], pts[3][0], pts[3][1], pts[4][0], pts[4][1]);

      // Right face (burnt ochre #D97A2B)
      const cR = 0.85 + 0.12 * phase;
      fill(0.851 * cR, 0.478 * cR, 0.169 * cR);
      quad(cc[0], cc[1], pts[0][0], pts[0][1], pts[1][0], pts[1][1], pts[2][0], pts[2][1]);
    }
  }
}
