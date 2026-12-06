// Cyanotype Botanical Photogram - Infinite Library (Sketch 2D)
param("fronds", 9, 4, 16);
param("umbels", 7, 3, 14);
param("sway", 0.22, 0.0, 0.8);
param("density", 18, 8, 30);

function draw(t) {
  // Deep Prussian-blue sensitizer ground (#0B2D5C)
  background(0.043, 0.176, 0.361);
  const w = width;
  const h = height;

  // Hand-coated emulsion brush bands (subtle cerulean washes)
  noStroke();
  for (let b = 0; b < 14; b++) {
    const u = b / 13;
    const by = h * (0.06 + u * 0.88);
    const bh = h * (0.045 + 0.025 * sin(b * 2.1));
    fill(0.105, 0.345, 0.612, 0.16 + 0.08 * sin(b * 1.7));
    rect(w * 0.055, by, w * 0.89, bh);
  }

  // Unexposed paper-white registration border
  noFill();
  strokeWeight(w * 0.018);
  stroke(0.918, 0.949, 0.976, 0.92);
  rect(w * 0.032, h * 0.032, w * 0.936, h * 0.936);

  strokeWeight(1.5);
  stroke(0.043, 0.176, 0.361, 0.75);
  rect(w * 0.055, h * 0.055, w * 0.89, h * 0.89);

  // Botanical algae / fern fronds rising diagonally from lower-left
  const nFronds = Math.floor(fronds);
  for (let f = 0; f < nFronds; f++) {
    const fu = f / max(1, nFronds - 1);
    const x0 = w * (0.14 + fu * 0.42);
    const y0 = h * 0.91;
    const len = h * (0.48 + 0.28 * sin(f * 1.9 + 0.4));
    const baseAng = -1.32 + (fu - 0.5) * 0.62 + sin(t * sway + f * 0.7) * 0.04;

    const segs = Math.floor(density);
    let px = x0;
    let py = y0;
    for (let s = 1; s <= segs; s++) {
      const su = s / segs;
      const ang = baseAng + sin(su * 3.2 + f * 1.1 + t * sway * 0.6) * 0.24;
      const step = len / segs;
      const nx = px + cos(ang) * step;
      const ny = py + sin(ang) * step;

      // Main stem silhouette (pale exposed ivory)
      strokeWeight(max(1.4, (1.0 - su * 0.72) * w * 0.007));
      stroke(0.91, 0.945, 0.975, 0.88 - su * 0.25);
      line(px, py, nx, ny);

      // Opposite pinnate leaflets
      if (s > 2 && s < segs) {
        const leafLen = w * (0.045 + 0.035 * sin(su * PI)) * (1.0 - su * 0.45);
        for (let side = -1; side <= 1; side += 2) {
          const lang = ang + side * (0.85 - su * 0.25);
          const lx = nx + cos(lang) * leafLen;
          const ly = ny + sin(lang) * leafLen;
          noStroke();
          fill(0.84, 0.91, 0.96, 0.55 - su * 0.2);
          push();
          translate((nx + lx) * 0.5, (ny + ly) * 0.5);
          rotate(lang);
          ellipse(0, 0, leafLen * 0.95, leafLen * 0.26);
          pop();
        }
      }
      px = nx;
      py = ny;
    }

    // Terminal radial umbel burst
    const rays = Math.floor(umbels) + (f % 3);
    for (let r = 0; r < rays; r++) {
      const ra = baseAng - 1.1 + (r / max(1, rays - 1)) * 2.2;
      const rlen = w * (0.045 + (r % 2) * 0.028);
      const rx = px + cos(ra) * rlen;
      const ry = py + sin(ra) * rlen;
      strokeWeight(1.4);
      stroke(0.93, 0.96, 0.985, 0.78);
      line(px, py, rx, ry);
      noStroke();
      fill(0.95, 0.975, 0.995, 0.86);
      ellipse(rx, ry, w * 0.014, w * 0.014);
    }
  }

  // Fine specimen catalog ticks along top margin
  strokeWeight(1.4);
  stroke(0.85, 0.91, 0.96, 0.55);
  for (let k = 0; k < 24; k++) {
    const tx = w * (0.10 + k * 0.034);
    const th = (k % 5 === 0) ? h * 0.022 : h * 0.011;
    line(tx, h * 0.075, tx, h * 0.075 + th);
  }
}