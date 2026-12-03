// Kirigami Radial Pleats - Infinite Library (Sketch 2D)
param("blades", 28, 16, 40);
param("twist", 0.42, 0.1, 0.85);
param("aperture", 0.24, 0.14, 0.36);
param("breathe", 0.35, 0.0, 1.0);

function draw(t) {
  // Warm Japanese washi ground (#EAE5DC)
  background(0.918, 0.898, 0.863);
  const w = width;
  const h = height;
  const cx = w * 0.5;
  const cy = h * 0.5;
  const n = floor(blades);

  // Outer terracotta paper ring (#C93B25)
  const outerR = w * 0.43;
  const midR = w * 0.345;
  const innerR = w * aperture * 0.55;

  // Soft cast drop shadow beneath the cut disc
  noStroke();
  fill(0.18, 0.16, 0.15, 0.14);
  circle(cx + 8, cy + 12, outerR * 2.02);

  fill(0.788, 0.231, 0.145);
  stroke(0.32, 0.11, 0.08, 0.55);
  strokeWeight(2.0);
  circle(cx, cy, outerR * 2.0);

  // Dark inner cavity behind lifted blades
  noStroke();
  fill(0.145, 0.141, 0.149);
  circle(cx, cy, midR * 2.0);

  // Alternating folded paper blades (lit ivory face + slate shadow face)
  const phase = sin(t * 0.85) * 0.12 * breathe;
  for (let i = 0; i < n; i++) {
    const a0 = (i / n) * (PI * 2.0) + phase;
    const a1 = ((i + 0.52) / n) * (PI * 2.0) + phase;
    const aTip = ((i + twist) / n) * (PI * 2.0) + phase;

    const x0 = cx + cos(a0) * midR;
    const y0 = cy + sin(a0) * midR;
    const x1 = cx + cos(a1) * midR;
    const y1 = cy + sin(a1) * midR;

    const xt = cx + cos(aTip) * innerR;
    const yt = cy + sin(aTip) * innerR;

    const aMid = (a0 + aTip) * 0.5 + 0.06;
    const xm = cx + cos(aMid) * (midR * 0.56);
    const ym = cy + sin(aMid) * (midR * 0.56);

    // Shadowed underside facet
    noStroke();
    const sh = 0.28 + 0.12 * sin(a0 * 2.0 + 0.8);
    fill(sh, sh * 0.98, sh * 0.96, 0.96);
    triangle(x0, y0, xm, ym, xt, yt);

    // Sunlit folded ivory face
    const lit = 0.86 + 0.10 * cos(a0 - 0.7);
    fill(lit, lit * 0.98, lit * 0.95);
    triangle(x1, y1, xm, ym, xt, yt);

    // Crisp fold ridge hairline
    stroke(0.16, 0.15, 0.16, 0.55);
    strokeWeight(1.1);
    line(xm, ym, xt, yt);
  }

  // Central terracotta medallion disc
  noStroke();
  fill(0.788, 0.231, 0.145);
  circle(cx, cy, innerR * 2.05);
  stroke(0.92, 0.90, 0.86, 0.45);
  strokeWeight(1.4);
  noFill();
  circle(cx, cy, innerR * 1.65);

  // Precision perimeter registration ticks
  stroke(0.15, 0.15, 0.17, 0.35);
  strokeWeight(1.2);
  for (let k = 0; k < 36; k++) {
    const ka = (k / 36) * (PI * 2.0);
    const rA = outerR + 14;
    const rB = outerR + (k % 3 === 0 ? 28 : 20);
    line(cx + cos(ka) * rA, cy + sin(ka) * rA, cx + cos(ka) * rB, cy + sin(ka) * rB);
  }
}