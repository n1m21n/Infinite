// Cyanotype Botanical Herbarium - Infinite Library (Sketch 2D)
param("depth", 5, 3, 6);
param("spread", 0.46, 0.25, 0.75);
param("sway", 0.35, 0.0, 1.0);
param("exposure", 0.85, 0.5, 1.2);

function draw(t) {
  // Deep Prussian-blue sensitized ground (#092652)
  background(0.035, 0.149, 0.322);
  const w = width;
  const h = height;
  const ph = t * 0.35;
  const maxD = floor(depth);

  // Subtle horizontal chemical brush-wash striations
  noStroke();
  for (let i = 0; i < 24; i++) {
    const y = (i / 24) * h;
    const tone = 0.03 + 0.025 * sin(i * 1.7 + 0.4);
    fill(0.03 + tone * 0.4, 0.14 + tone, 0.31 + tone * 1.4, 0.45);
    rect(0, y, w, h / 24 + 2);
  }

  // Soft solar halo behind primary specimen
  for (let r = 6; r >= 1; r--) {
    const rad = w * (0.14 + r * 0.075);
    fill(0.08, 0.26, 0.52, 0.085 * exposure);
    circle(w * 0.5, h * 0.54, rad);
  }

  // Recursive dichotomous algae frond helper
  function drawFrond(x, y, ang, len, thick, lvl, side) {
    if (lvl <= 0 || len < 4) return;
    const bend = sin(ph + lvl * 0.9 + side) * 0.06 * sway;
    const a1 = ang + bend;
    const mx = x + cos(a1) * len * 0.52 - sin(a1) * len * 0.08 * side;
    const my = y + sin(a1) * len * 0.52 + cos(a1) * len * 0.08 * side;
    const nx = x + cos(a1) * len;
    const ny = y + sin(a1) * len;

    // Translucent outer cyan-halo bleed
    stroke(0.45, 0.68, 0.90, 0.28 * exposure);
    strokeWeight(thick * 2.2);
    line(x, y, mx, my);
    line(mx, my, nx, ny);

    // Crisp sun-bleached paper-white core (#E6F1FB)
    const bright = 0.62 + 0.34 * (lvl / maxD);
    stroke(0.86 * bright, 0.93 * bright, 0.99 * bright, 0.88 * exposure);
    strokeWeight(thick);
    line(x, y, mx, my);
    line(mx, my, nx, ny);

    const sp = spread * (0.85 + 0.15 * sin(lvl * 1.3));
    drawFrond(nx, ny, a1 - sp, len * 0.71, thick * 0.72, lvl - 1, -1);
    drawFrond(nx, ny, a1 + sp * 0.92, len * 0.68, thick * 0.70, lvl - 1, 1);
  }

  // Primary central Dictyota specimen cluster
  const baseX = w * 0.5;
  const baseY = h * 0.78;
  const fan = [-0.95, -0.52, -0.14, 0.22, 0.60, 0.98];
  for (let i = 0; i < fan.length; i++) {
    const a = -PI * 0.5 + fan[i] * 0.78;
    const l = h * (0.145 + (i % 2) * 0.028);
    drawFrond(baseX + fan[i] * 18, baseY, a, l, 7.5, maxD, (i % 2 === 0) ? 1 : -1);
  }

  // Secondary upper-left & upper-right floating spores / smaller fronds
  drawFrond(w * 0.22, h * 0.30, -PI * 0.45, h * 0.068, 4.2, max(2, maxD - 1), 1);
  drawFrond(w * 0.78, h * 0.28, -PI * 0.55, h * 0.065, 4.0, max(2, maxD - 1), -1);

  // Fine root rhizoids & micro-bubbles
  noStroke();
  for (let i = 0; i < 42; i++) {
    const ang = i * 2.39996;
    const rad = w * (0.04 + 0.38 * ((i * 37 % 100) / 100));
    const px = w * 0.5 + cos(ang) * rad;
    const py = h * 0.50 + sin(ang) * rad * 0.85;
    fill(0.84, 0.92, 0.99, 0.35 + 0.25 * sin(i + ph));
    circle(px, py, 1.5 + (i % 3) * 1.1);
  }

  // Archival plate double border & specimen label plaque
  const m = w * 0.055;
  noFill();
  stroke(0.84, 0.92, 0.99, 0.68);
  strokeWeight(2.0);
  rect(m, m, w - m * 2, h - m * 2);
  stroke(0.60, 0.78, 0.95, 0.38);
  strokeWeight(1.0);
  rect(m + 8, m + 8, w - (m + 8) * 2, h - (m + 8) * 2);

  // Specimen caption plate at bottom center
  noStroke();
  fill(0.05, 0.19, 0.39, 0.88);
  rect(w * 0.31, h * 0.845, w * 0.38, h * 0.065);
  stroke(0.85, 0.93, 0.99, 0.65);
  strokeWeight(1.2);
  noFill();
  rect(w * 0.31, h * 0.845, w * 0.38, h * 0.065);
  noStroke();
  fill(0.88, 0.94, 1.0, 0.85);
  rect(w * 0.35, h * 0.866, w * 0.30, 3.0);
  fill(0.70, 0.84, 0.96, 0.75);
  rect(w * 0.39, h * 0.884, w * 0.22, 2.2);
}