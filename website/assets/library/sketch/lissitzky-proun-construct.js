// Lissitzky Proun Construct - Infinite Library (Sketch 2D)
param("tilt", 0.42, 0.15, 0.75);
param("beams", 7, 4, 11);
param("tension", 0.68, 0.2, 1.0);
param("drift", 0.18, 0.0, 0.5);

function draw(t) {
  // Warm plaster ground (#D9D6CE)
  background(0.851, 0.839, 0.808);
  const w = width;
  const h = height;
  const cx = w * 0.5;
  const cy = h * 0.5;
  const sway = sin(t * 0.45) * drift * 18.0;

  // Fine architectural drafting grid & registration hairlines
  strokeWeight(0.8);
  for (let i = 1; i < 8; i++) {
    const gx = (w / 8) * i;
    const gy = (h / 8) * i;
    stroke(0.42, 0.41, 0.38, 0.12);
    line(gx, w * 0.06, gx, h - w * 0.06);
    line(w * 0.06, gy, w - w * 0.06, gy);
  }

  // Outer constructivist margin frame
  noFill();
  stroke(0.14, 0.14, 0.16, 0.35);
  strokeWeight(1.4);
  rect(w * 0.055, h * 0.055, w * 0.89, h * 0.89);

  // Lower-left monumental oxblood planetary arc (#5A171C)
  noStroke();
  fill(0.353, 0.090, 0.110, 0.96);
  circle(w * 0.24, h * 0.96, w * 0.52);

  // Inner concentric tonal ring inside lower arc
  noFill();
  stroke(0.24, 0.05, 0.07, 0.65);
  strokeWeight(2.5);
  circle(w * 0.24, h * 0.96, w * 0.36);

  // Upper-left floating oxblood disc
  noStroke();
  fill(0.353, 0.090, 0.110, 0.94);
  circle(w * 0.26 + sway * 0.3, h * 0.22, w * 0.13);

  // Vermilion diagonal tension bars behind central prism (#B31D28)
  const ang = -tilt * 1.15;
  const dx = cos(ang);
  const dy = sin(ang);
  const nx = -dy;
  const ny = dx;

  function drawQuad(x0, y0, x1, y1, x2, y2, x3, y3, r, g, b, a) {
    fill(r, g, b, a);
    beginShape();
    vertex(x0, y0);
    vertex(x1, y1);
    vertex(x2, y2);
    vertex(x3, y3);
    endShape(CLOSE);
  }

  // Primary crimson diagonal bar
  const bx = cx + w * 0.10 + sway * 0.5;
  const by = cy - h * 0.04;
  const blen = w * 0.42 * tension;
  const bw = w * 0.028;
  drawQuad(
    bx - dx * blen * 0.45 - nx * bw, by - dy * blen * 0.45 - ny * bw,
    bx + dx * blen * 0.55 - nx * bw, by + dy * blen * 0.55 - ny * bw,
    bx + dx * blen * 0.55 + nx * bw, by + dy * blen * 0.55 + ny * bw,
    bx - dx * blen * 0.45 + nx * bw, by - dy * blen * 0.45 + ny * bw,
    0.702, 0.114, 0.157, 0.95
  );

  // Counter-diagonal crimson bar
  const cang = 0.92 + tilt * 0.3;
  const cdx = cos(cang);
  const cdy = sin(cang);
  const cnx = -cdy;
  const cny = cdx;
  const cx2 = cx + w * 0.14 - sway * 0.4;
  const cy2 = cy + h * 0.03;
  const clen = w * 0.34 * tension;
  const cw2 = w * 0.022;
  drawQuad(
    cx2 - cdx * clen * 0.5 - cnx * cw2, cy2 - cdy * clen * 0.5 - cny * cw2,
    cx2 + cdx * clen * 0.5 - cnx * cw2, cy2 + cdy * clen * 0.5 - cny * cw2,
    cx2 + cdx * clen * 0.5 + cnx * cw2, cy2 + cdy * clen * 0.5 + cny * cw2,
    cx2 - cdx * clen * 0.5 + cnx * cw2, cy2 - cdy * clen * 0.5 + cny * cw2,
    0.702, 0.114, 0.157, 0.92
  );

  // Central axonometric floating prism (3 shaded faces)
  const px = cx + w * 0.08 + sway * 0.6;
  const py = cy - h * 0.18;
  const pw = w * 0.15;
  const ph = h * 0.19;
  const ax = w * 0.08;
  const ay = -h * 0.055;

  // Top face (light slate)
  drawQuad(
    px - pw * 0.5, py - ph * 0.25,
    px + pw * 0.25, py - ph * 0.48,
    px + pw * 0.25 + ax, py - ph * 0.48 + ay,
    px - pw * 0.5 + ax, py - ph * 0.25 + ay,
    0.58, 0.59, 0.61, 0.98
  );
  // Left face (medium slate)
  drawQuad(
    px - pw * 0.5, py - ph * 0.25,
    px + pw * 0.25, py - ph * 0.48,
    px + pw * 0.25, py + ph * 0.45,
    px - pw * 0.5, py + ph * 0.68,
    0.34, 0.35, 0.38, 0.98
  );
  // Right shadow face (deep charcoal)
  drawQuad(
    px + pw * 0.25, py - ph * 0.48,
    px + pw * 0.25 + ax, py - ph * 0.48 + ay,
    px + pw * 0.25 + ax, py + ph * 0.45 + ay,
    px + pw * 0.25, py + ph * 0.45,
    0.133, 0.141, 0.157, 0.98
  );

  // Suspended structural steel beams & cantilevers
  for (let i = 0; i < beams; i++) {
    const u = i / max(1, beams - 1);
    const rx = w * (0.28 + u * 0.46) + sin(t * 0.35 + i) * drift * 8.0;
    const ry = h * (0.44 + ((i * 37) % 100) / 310.0);
    const len = w * (0.12 + 0.14 * ((i % 3) / 2.0));
    const thick = w * (0.011 + 0.008 * (i % 2));
    const ba = 1.22 + (i % 3 - 1) * 0.14;
    const bdx = cos(ba);
    const bdy = sin(ba);
    const bnx = -bdy;
    const bny = bdx;
    const colTone = (i % 2 === 0) ? 0.14 : 0.42;
    drawQuad(
      rx - bdx * len * 0.5 - bnx * thick, ry - bdy * len * 0.5 - bny * thick,
      rx + bdx * len * 0.5 - bnx * thick, ry + bdy * len * 0.5 - bny * thick,
      rx + bdx * len * 0.5 + bnx * thick, ry + bdy * len * 0.5 + bny * thick,
      rx - bdx * len * 0.5 + bnx * thick, ry - bdy * len * 0.5 + bny * thick,
      colTone, colTone + 0.01, colTone + 0.02, 0.95
    );
  }

  // Left cantilever dark slab
  drawQuad(
    w * 0.055, h * 0.46,
    w * 0.24, h * 0.42,
    w * 0.26, h * 0.53,
    w * 0.055, h * 0.58,
    0.16, 0.17, 0.20, 0.96
  );

  // Right oblique burgundy/vermilion wedge
  drawQuad(
    w * 0.84, h * 0.35,
    w * 0.945, h * 0.48,
    w * 0.945, h * 0.68,
    w * 0.78, h * 0.47,
    0.29, 0.09, 0.10, 0.96
  );

  // Fine drafting vectors & crosshairs
  stroke(0.133, 0.141, 0.157, 0.85);
  strokeWeight(1.5);
  line(w * 0.20, h * 0.25, w * 0.31, h * 0.35);
  line(w * 0.12, h * 0.84, w * 0.23, h * 0.79);
  stroke(0.702, 0.114, 0.157, 0.90);
  line(w * 0.11, h * 0.82, w * 0.19, h * 0.83);
}
