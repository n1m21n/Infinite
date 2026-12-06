// Mezzotint Copperplate Etching - Infinite Library (Sketch 2D)
param("hatches", 44, 24, 72);
param("burnish", 0.72, 0.35, 1.0);
param("drift", 0.18, 0.0, 0.6);
param("rings", 12, 6, 20);

function draw(t) {
  // Deep lampblack copperplate ground (#110E0C)
  background(0.067, 0.055, 0.047);
  const w = width;
  const h = height;

  // Rocker-textured diagonal burin cross-hatching
  const nH = Math.floor(hatches);
  strokeWeight(1.1);
  for (let i = 0; i < nH; i++) {
    const u = i / max(1, nH - 1);
    const x = w * (0.08 + u * 0.84);
    stroke(0.24, 0.19, 0.15, 0.34);
    line(x, h * 0.08, x + w * 0.09, h * 0.92);
    stroke(0.18, 0.14, 0.11, 0.28);
    line(w * 0.08, h * (0.08 + u * 0.84), w * 0.92, h * (0.08 + u * 0.84) - h * 0.06);
  }

  // Burnished chiaroscuro planetary sphere (top-left key light)
  const cx = w * 0.50;
  const cy = h * 0.49;
  const maxR = w * 0.33;
  const nR = Math.floor(rings);
  noFill();
  for (let r = nR; r >= 1; r--) {
    const ru = r / nR;
    const rad = maxR * ru;
    const ox = -maxR * 0.22 * (1.0 - ru);
    const oy = -maxR * 0.22 * (1.0 - ru);
    const glow = pow(1.0 - ru * 0.78, 1.7) * burnish;
    strokeWeight(maxR / nR * 1.45);
    stroke(0.22 + 0.64 * glow, 0.17 + 0.54 * glow, 0.13 + 0.42 * glow, 0.82);
    ellipse(cx + ox, cy + oy, rad * 2.0, rad * 2.0);
  }

  // Fine engraved meridional & latitudinal copperplate arcs
  strokeWeight(1.5);
  for (let m = 0; m < 10; m++) {
    const ang = m * 0.31415 + sin(t * drift) * 0.14;
    const rx = maxR * abs(cos(ang));
    stroke(0.84, 0.74, 0.60, 0.38 + 0.30 * sin(ang));
    ellipse(cx, cy, max(4.0, rx * 2.0), maxR * 2.0);
  }

  // Burnished specular crescent & orbital hairlines
  strokeWeight(2.2);
  stroke(0.92, 0.85, 0.74, 0.85);
  beginShape();
  for (let s = 0; s <= 40; s++) {
    const a = -2.65 + (s / 40) * 1.55 + sin(t * drift * 0.5) * 0.08;
    vertex(cx + cos(a) * maxR * 0.94, cy + sin(a) * maxR * 0.94);
  }
  endShape();

  // Outer copperplate bevel plate-mark
  noFill();
  strokeWeight(2.0);
  stroke(0.55, 0.44, 0.34, 0.68);
  rect(w * 0.06, h * 0.06, w * 0.88, h * 0.88);
  strokeWeight(1.0);
  stroke(0.84, 0.74, 0.60, 0.45);
  rect(w * 0.075, h * 0.075, w * 0.85, h * 0.85);
}