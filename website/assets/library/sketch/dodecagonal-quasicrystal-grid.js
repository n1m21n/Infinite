// Dodecagonal Quasicrystal Grid - Infinite Library (Sketch 2D)
param("shells", 7, 4, 10);
param("phason", 0.35, 0.0, 1.0);
param("speed", 0.3, 0.0, 1.0);
param("scale", 0.88, 0.5, 1.2);

function draw(t) {
  // Warm archival stone-cream paper (#E4DFD3) so mean luma stays below 228
  background(0.894, 0.875, 0.827);
  const w = width;
  const h = height;
  const cx = w * 0.5;
  const cy = h * 0.5;
  const R = min(w, h) * 0.44 * scale;

  // Fine radial 12-fold construction axes
  strokeWeight(0.8);
  stroke(0.55, 0.53, 0.49, 0.28);
  for (let k = 0; k < 12; k++) {
    const a = (k / 12) * TAU;
    line(cx + cos(a) * R * 0.08, cy + sin(a) * R * 0.08, cx + cos(a) * R * 1.08, cy + sin(a) * R * 1.08);
  }

  // Dual interleaved 12-fold quasicrystal vertex rings (Carbon Ink & Vermilion)
  const nShells = Math.floor(shells);
  const shiftA = sin(t * speed) * phason * 0.14;

  for (let s = 1; s <= nShells; s++) {
    const u = s / nShells;
    const rad = R * (0.14 + u * 0.86);
    const nPts = 12 * s;

    // Carbon ink strut ring
    noFill();
    strokeWeight(1.8);
    stroke(0.078, 0.082, 0.094, 0.65);
    beginShape();
    for (let i = 0; i <= nPts; i++) {
      const a = (i / nPts) * TAU + (s % 2) * (PI / 12);
      const rMod = rad * (1.0 + 0.055 * cos(12.0 * a + t * speed * 0.6));
      vertex(cx + cos(a) * rMod, cy + sin(a) * rMod);
    }
    endShape();

    // Interleaved nodes
    noStroke();
    for (let i = 0; i < nPts; i++) {
      const a = (i / nPts) * TAU + (s % 2) * (PI / 12);
      const rMod = rad * (1.0 + 0.055 * cos(12.0 * a + t * speed * 0.6));
      const x1 = cx + cos(a) * rMod;
      const y1 = cy + sin(a) * rMod;

      // Carbon ink dot (#141518)
      fill(0.078, 0.082, 0.094, 0.94);
      circle(x1, y1, w * (0.015 - u * 0.005));

      // Phason-shifted vermilion twin (#D92323)
      const a2 = a + shiftA + PI / 12;
      const rMod2 = rad * (0.965 + 0.065 * sin(12.0 * a2 - t * speed * 0.5));
      const x2 = cx + cos(a2) * rMod2;
      const y2 = cy + sin(a2) * rMod2;
      fill(0.851, 0.137, 0.137, 0.90);
      circle(x2, y2, w * (0.014 - u * 0.0045));

      // Connect close phason pairs with hairline vector
      if ((i + s) % 3 === 0) {
        strokeWeight(0.9);
        stroke(0.078, 0.082, 0.094, 0.32);
        line(x1, y1, x2, y2);
        noStroke();
      }
    }
  }

  // Outer crisp framing ring & index ticks
  noFill();
  strokeWeight(2.2);
  stroke(0.078, 0.082, 0.094, 0.9);
  circle(cx, cy, R * 2.16);
}