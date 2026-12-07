// Hilma Altarpiece Prism - Infinite Library (Sketch 2D)
param("rays", 36, 18, 64);
param("tiers", 12, 6, 18);
param("shimmer", 0.35, 0.0, 1.0);
param("drift", 0.20, 0.0, 0.8);

function draw(t) {
  const w = width;
  const h = height;
  // Deep obsidian charcoal ground (#0D0E10)
  background(0.051, 0.055, 0.063);

  const cx = w * 0.5;
  const sunY = h * 0.30;
  const sunR = min(w, h) * 0.255;

  // Outer periwinkle-lavender halo ring
  noStroke();
  fill(0.55, 0.60, 0.78, 0.92);
  circle(cx, sunY, sunR * 2.04);

  // Sage-emerald corona ring behind rays
  fill(0.24, 0.43, 0.34, 0.96);
  circle(cx, sunY, sunR * 1.78);

  // Radiating chromatic prism rays
  const nRays = Math.floor(rays);
  const rayColors = [
    [0.92, 0.78, 0.30],
    [0.26, 0.56, 0.76],
    [0.84, 0.34, 0.28],
    [0.72, 0.78, 0.54]
  ];
  for (let i = 0; i < nRays; i++) {
    const a = (i / nRays) * TAU + t * drift * 0.15;
    const da = (TAU / nRays) * 0.34;
    const rc = rayColors[i % rayColors.length];
    const rOut = sunR * (0.86 + 0.04 * sin(t * 1.2 + i * 0.7) * shimmer);
    const rIn = sunR * 0.56;
    fill(rc[0], rc[1], rc[2], 0.90);
    beginShape();
    vertex(cx + cos(a - da) * rIn, sunY + sin(a - da) * rIn);
    vertex(cx + cos(a) * rOut, sunY + sin(a) * rOut);
    vertex(cx + cos(a + da) * rIn, sunY + sin(a + da) * rIn);
    endShape(CLOSE);
  }

  // Burnished gold-leaf central solar disc
  fill(0.76, 0.56, 0.22, 0.98);
  circle(cx, sunY, sunR * 1.24);
  fill(0.83, 0.64, 0.27, 0.45);
  circle(cx, sunY, sunR * 1.04);

  // Stepped evolutionary spectral pyramid
  const apexY = sunY + sunR * 0.28;
  const baseY = h * 0.93;
  const halfBase = w * 0.41;
  const nTiers = Math.floor(tiers);
  const cols = [
    [0.78, 0.24, 0.18],
    [0.84, 0.52, 0.26],
    [0.88, 0.76, 0.42],
    [0.18, 0.36, 0.24],
    [0.24, 0.48, 0.68],
    [0.30, 0.38, 0.58],
    [0.44, 0.36, 0.58]
  ];

  for (let row = 0; row < nTiers; row++) {
    const u0 = row / nTiers;
    const u1 = (row + 1) / nTiers;
    const y0 = apexY + (baseY - apexY) * u0;
    const y1 = apexY + (baseY - apexY) * u1;
    const hw0 = halfBase * u0;
    const hw1 = halfBase * u1;
    const fade = 1.0 - 0.58 * (1.0 - u1);

    for (let c = 0; c < 7; c++) {
      const f0 = (c / 7) * 2.0 - 1.0;
      const f1 = ((c + 1) / 7) * 2.0 - 1.0;
      const baseCol = cols[c];
      const rCol = baseCol[0] * u1 + 0.92 * (1.0 - u1) * 0.85;
      const gCol = baseCol[1] * u1 + 0.90 * (1.0 - u1) * 0.85;
      const bCol = baseCol[2] * u1 + 0.88 * (1.0 - u1) * 0.85;
      fill(rCol * (0.85 + 0.15 * fade), gCol * (0.85 + 0.15 * fade), bCol * (0.85 + 0.15 * fade), 0.96);
      stroke(0.92, 0.88, 0.80, 0.65);
      strokeWeight(1.1);
      beginShape();
      vertex(cx + hw0 * f0, y0);
      vertex(cx + hw0 * f1, y0);
      vertex(cx + hw1 * f1, y1);
      vertex(cx + hw1 * f0, y1);
      endShape(CLOSE);
    }

    // Central golden lotus medallion per tier
    const my = (y0 + y1) * 0.5;
    const mh = (y1 - y0) * 0.42;
    const mw = max(6.0, (hw0 + hw1) * 0.11);
    noStroke();
    fill(0.78, 0.58, 0.22, 0.95);
    ellipse(cx, my, mw * 2.0, mh * 2.0);
    stroke(0.14, 0.20, 0.16, 0.75);
    strokeWeight(1.0);
    for (let p = 0; p < 6; p++) {
      const pa = (p / 6) * PI + t * drift * 0.3;
      line(cx - cos(pa) * mw * 0.85, my - sin(pa) * mh * 0.85,
           cx + cos(pa) * mw * 0.85, my + sin(pa) * mh * 0.85);
    }
  }

  // Apex triangle eye
  noStroke();
  fill(0.08, 0.08, 0.10, 0.98);
  beginShape();
  vertex(cx, apexY - h * 0.028);
  vertex(cx + w * 0.024, apexY + h * 0.018);
  vertex(cx - w * 0.024, apexY + h * 0.018);
  endShape(CLOSE);
  fill(0.90, 0.72, 0.32, 0.98);
  circle(cx, apexY + h * 0.002, w * 0.012);
}