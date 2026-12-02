// Girih Decagon Interlace - Infinite Library (Sketch 2D)
param("symmetry", 10, 8, 12);
param("rings", 4, 2, 6);
param("ribbonWidth", 6.5, 3.0, 12.0);
param("drift", 0.10, 0.0, 0.5);

function draw(t) {
  // Deep limestone-umber night ground (#1A1612)
  background(0.102, 0.086, 0.071);
  const w = width;
  const h = height;
  const cx = w * 0.5;
  const cy = h * 0.5;
  const maxR = min(w, h) * 0.44;
  const nSym = floor(symmetry);
  const nRings = floor(rings);
  const ph = t * drift;

  // Pass 1: Faint geometric compass construction circles & radial axes
  noFill();
  stroke(0.788, 0.718, 0.600, 0.14);
  strokeWeight(1.0);
  for (let r = 1; r <= nRings + 1; r++) {
    const rad = (r / (nRings + 1)) * maxR;
    ellipse(cx, cy, rad * 2, rad * 2);
  }
  for (let i = 0; i < nSym * 2; i++) {
    const a = (i * TAU) / (nSym * 2) + ph * 0.2;
    line(cx, cy, cx + cos(a) * maxR * 1.05, cy + sin(a) * maxR * 1.05);
  }

  // Pass 2: Lapis & terracotta star-polygon infill medallions
  noStroke();
  for (let r = nRings; r >= 1; r--) {
    const rad = (r / nRings) * maxR;
    const inner = rad * 0.62;
    fill(r % 2 === 0 ? 0.176 : 0.557, r % 2 === 0 ? 0.310 : 0.416, r % 2 === 0 ? 0.431 : 0.239, 0.42);
    beginShape();
    for (let i = 0; i <= nSym * 2; i++) {
      const a = (i * TAU) / (nSym * 2) + ph * (r % 2 === 0 ? 0.2 : -0.15);
      const rr = i % 2 === 0 ? rad : inner;
      vertex(cx + cos(a) * rr, cy + sin(a) * rr);
    }
    endShape();
  }

  // Pass 3: Interlaced double-ribbon Girih strapwork
  noFill();
  for (let r = 1; r <= nRings; r++) {
    const rad = (r / nRings) * maxR * 0.96;
    const midR = rad * 0.74;
    const spin = ph * (r % 2 === 0 ? 0.2 : -0.15);

    // Dark shadow casing under ribbon
    stroke(0.05, 0.04, 0.03, 0.85);
    strokeWeight(ribbonWidth + 4.5);
    for (let i = 0; i < nSym; i++) {
      const a0 = (i * TAU) / nSym + spin;
      const a1 = ((i + 2) * TAU) / nSym + spin;
      const am = ((i + 1) * TAU) / nSym + spin;
      line(cx + cos(a0) * rad, cy + sin(a0) * rad, cx + cos(am) * midR, cy + sin(am) * midR);
      line(cx + cos(am) * midR, cy + sin(am) * midR, cx + cos(a1) * rad, cy + sin(a1) * rad);
    }

    // Warm ivory limestone strapwork
    stroke(0.867, 0.812, 0.710, 0.92);
    strokeWeight(ribbonWidth);
    for (let i = 0; i < nSym; i++) {
      const a0 = (i * TAU) / nSym + spin;
      const a1 = ((i + 2) * TAU) / nSym + spin;
      const am = ((i + 1) * TAU) / nSym + spin;
      line(cx + cos(a0) * rad, cy + sin(a0) * rad, cx + cos(am) * midR, cy + sin(am) * midR);
      line(cx + cos(am) * midR, cy + sin(am) * midR, cx + cos(a1) * rad, cy + sin(a1) * rad);
    }

    // Fine gold-ochre inner filament
    stroke(0.820, 0.651, 0.345, 0.75);
    strokeWeight(1.2);
    for (let i = 0; i < nSym; i++) {
      const a0 = (i * TAU) / nSym + spin;
      const am = ((i + 1) * TAU) / nSym + spin;
      line(cx + cos(a0) * rad, cy + sin(a0) * rad, cx + cos(am) * midR, cy + sin(am) * midR);
    }
  }

  // Pass 4: Outer octagonal frame border
  stroke(0.788, 0.718, 0.600, 0.55);
  strokeWeight(2.0);
  beginShape();
  for (let i = 0; i <= nSym; i++) {
    const a = (i * TAU) / nSym + ph * 0.2;
    vertex(cx + cos(a) * maxR * 1.02, cy + sin(a) * maxR * 1.02);
  }
  endShape();
}
