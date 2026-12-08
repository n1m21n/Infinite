// Ise Katagami Stencil - Infinite Library (Sketch 2D)
param("rosettes", 5, 3, 8);
param("petals", 24, 12, 36);
param("drift", 0.22, 0.0, 0.8);
param("stipple", 18, 8, 32);

function draw(t) {
  // Deep kakishibu persimmon-tanned washi ground (#1E1916)
  background(0.118, 0.098, 0.086);
  const w = width;
  const h = height;

  // Fine silk-thread reinforcement grid (itoire)
  strokeWeight(0.8);
  stroke(0.48, 0.32, 0.21, 0.24);
  const nGrid = 28;
  for (let i = 1; i < nGrid; i++) {
    const p = (i / nGrid) * w;
    line(p, 0, p, h);
    line(0, p, w, p);
  }

  // Secondary karakusa cloud-scroll stencil arcs
  noFill();
  strokeWeight(1.8);
  stroke(0.918, 0.894, 0.843, 0.30);
  const nScroll = 14;
  for (let s = 0; s < nScroll; s++) {
    const sx = w * ((s * 0.618033) % 1.0);
    const sy = h * (((s * 0.381966) + 0.13) % 1.0);
    const sr = w * (0.045 + (s % 3) * 0.022);
    beginShape();
    for (let k = 0; k <= 28; k++) {
      const a = (k / 28) * 4.4 + s * 1.1 + sin(t * drift + s) * 0.15;
      const r = sr * (0.32 + 0.68 * (k / 28));
      vertex(sx + cos(a) * r, sy + sin(a) * r);
    }
    endShape();
  }

  // Primary perforated kiku chrysanthemum medallions
  const nRos = Math.floor(rosettes);
  const nPet = Math.floor(petals);
  const centers = [
    [0.50, 0.50, 0.23],
    [0.21, 0.23, 0.17],
    [0.79, 0.25, 0.16],
    [0.23, 0.78, 0.17],
    [0.78, 0.77, 0.18],
    [0.50, 0.14, 0.12],
    [0.14, 0.52, 0.12],
    [0.86, 0.50, 0.12]
  ];

  for (let c = 0; c < min(nRos + 2, centers.length); c++) {
    const cx = w * centers[c][0];
    const cy = h * centers[c][1];
    const R = w * centers[c][2];
    const spin = t * drift * (c % 2 === 0 ? 0.28 : -0.22) + c * 0.4;

    // Outer kiribori drill-punched dot ring
    noStroke();
    const nDots = Math.floor(stipple);
    for (let d = 0; d < nDots; d++) {
      const a = (d / nDots) * TAU - spin * 0.5;
      const dr = R * 1.08;
      fill(0.831, 0.294, 0.196, 0.85);
      circle(cx + cos(a) * dr, cy + sin(a) * dr, R * 0.055);
    }

    // Ivory resist-cut radial petals (#EAE4D7)
    noFill();
    strokeWeight(max(1.4, R * 0.022));
    stroke(0.918, 0.894, 0.843, 0.94);
    for (let p = 0; p < nPet; p++) {
      const a0 = (p / nPet) * TAU + spin;
      const a1 = a0 + (TAU / nPet) * 0.46;
      const rIn = R * 0.26;
      const rOut = R * 0.96;
      beginShape();
      vertex(cx + cos(a0) * rIn, cy + sin(a0) * rIn);
      vertex(cx + cos(a0) * rOut, cy + sin(a0) * rOut);
      vertex(cx + cos((a0 + a1) * 0.5) * (rOut * 1.04), cy + sin((a0 + a1) * 0.5) * (rOut * 1.04));
      vertex(cx + cos(a1) * rOut, cy + sin(a1) * rOut);
      vertex(cx + cos(a1) * rIn, cy + sin(a1) * rIn);
      endShape();
    }

    // Inner stamen collar & center perforation
    strokeWeight(2.0);
    stroke(0.918, 0.894, 0.843, 0.9);
    circle(cx, cy, R * 0.48);
    fill(0.831, 0.294, 0.196, 0.92);
    noStroke();
    circle(cx, cy, R * 0.16);
  }
}