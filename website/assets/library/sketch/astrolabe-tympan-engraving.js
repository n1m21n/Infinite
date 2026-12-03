// Astrolabe Tympan Engraving - Infinite Library (Sketch 2D)
param("reteSpin", 0.25, 0.0, 1.0);
param("arcs", 10, 5, 16);
param("tilt", 0.42, 0.2, 0.7);
param("ink", 0.82, 0.4, 1.0);

function draw(t) {
  // Aged parchment vellum ground (#E8DEC5)
  background(0.910, 0.871, 0.773);
  const w = width;
  const h = height;
  const cx = w * 0.5;
  const cy = h * 0.5;
  const R = w * 0.41;

  // Outer copperplate border
  noFill();
  stroke(0.137, 0.122, 0.106, 0.75 * ink);
  strokeWeight(2.0);
  rect(w * 0.055, h * 0.055, w * 0.89, h * 0.89);

  // Brass astrolabe mater disc
  noStroke();
  fill(0.765, 0.612, 0.306, 0.22);
  circle(cx, cy, R * 2.02);

  // Outer graduated limb rings
  noFill();
  stroke(0.137, 0.122, 0.106, 0.92 * ink);
  strokeWeight(2.6);
  circle(cx, cy, R * 2.0);
  strokeWeight(1.4);
  circle(cx, cy, R * 1.84);
  circle(cx, cy, R * 1.72);

  // 72 degree ticks around the limb
  for (let i = 0; i < 72; i++) {
    const a = (i / 72) * (PI * 2.0);
    const r0 = R * (i % 6 === 0 ? 0.86 : 0.92);
    const r1 = R;
    strokeWeight(i % 6 === 0 ? 2.0 : 1.0);
    stroke(0.137, 0.122, 0.106, 0.85 * ink);
    line(cx + cos(a) * r0, cy + sin(a) * r0, cx + cos(a) * r1, cy + sin(a) * r1);
  }

  // Meridian & horizon orthogonal axes
  stroke(0.231, 0.322, 0.400, 0.55 * ink);
  strokeWeight(1.3);
  line(cx - R * 0.86, cy, cx + R * 0.86, cy);
  line(cx, cy - R * 0.86, cx, cy + R * 0.86);

  // Stereographic almucantar altitude circles
  const nArcs = floor(arcs);
  noFill();
  for (let i = 1; i <= nArcs; i++) {
    const u = i / nArcs;
    const ry = cy - R * 0.38 * (1.0 - u) - R * 0.05;
    const rad = R * (0.14 + 0.68 * u);
    stroke(0.231, 0.322, 0.400, (0.35 + 0.35 * u) * ink);
    strokeWeight(i % 3 === 0 ? 1.6 : 0.9);
    circle(cx, ry, rad * 2.0);
  }

  // Unequal planetary hour arcs in lower hemisphere
  stroke(0.494, 0.169, 0.145, 0.48 * ink);
  strokeWeight(1.1);
  for (let k = -3; k <= 3; k++) {
    const ox = cx + k * R * 0.19;
    const oy = cy + R * 0.42;
    const ar = R * 0.425;
    beginShape();
    for (let s = 0; s <= 18; s++) {
      const a = PI * 1.12 + (s / 18) * (PI * 0.76);
      vertex(ox + cos(a) * ar, oy + sin(a) * ar);
    }
    endShape();
  }

  // Rotating eccentric ecliptic zodiac rete
  const spin = t * 0.18 * reteSpin;
  push();
  translate(cx, cy);
  rotate(spin);

  const ex = R * 0.16 * tilt;
  const ey = -R * 0.22 * tilt;
  const eR = R * 0.56;
  noFill();
  stroke(0.722, 0.537, 0.227, 0.95);
  strokeWeight(7.0);
  circle(ex, ey, eR * 2.0);
  stroke(0.137, 0.122, 0.106, 0.9 * ink);
  strokeWeight(1.6);
  circle(ex, ey, eR * 2.08);
  circle(ex, ey, eR * 1.92);

  // 12 zodiac divisions on the ecliptic ring
  for (let z = 0; z < 12; z++) {
    const za = (z / 12) * (PI * 2.0);
    line(ex + cos(za) * (eR * 0.92), ey + sin(za) * (eR * 0.92),
         ex + cos(za) * (eR * 1.08), ey + sin(za) * (eR * 1.08));
  }

  // Rete star-pointer daggers
  fill(0.494, 0.169, 0.145, 0.92);
  stroke(0.137, 0.122, 0.106, 0.85);
  strokeWeight(1.2);
  for (let s = 0; s < 6; s++) {
    const sa = (s / 6) * (PI * 2.0) + 0.35;
    const bx = ex + cos(sa) * eR;
    const by = ey + sin(sa) * eR;
    const tx = ex + cos(sa + 0.18) * (eR * 0.68);
    const ty = ey + sin(sa + 0.18) * (eR * 0.68);
    const nx = -sin(sa) * 7.0;
    const ny = cos(sa) * 7.0;
    triangle(bx - nx, by - ny, bx + nx, by + ny, tx, ty);
  }
  pop();

  // Rotating brass alidade rule & central pin
  push();
  translate(cx, cy);
  rotate(-spin * 0.65 - 0.52);
  fill(0.722, 0.537, 0.227, 0.90);
  stroke(0.137, 0.122, 0.106, 0.92);
  strokeWeight(1.8);
  rect(-R * 0.88, -8, R * 1.76, 16);
  // Central axis pin
  fill(0.494, 0.169, 0.145);
  circle(0, 0, 22);
  fill(0.910, 0.871, 0.773);
  circle(0, 0, 8);
  pop();

  // Suspension throne (kursi) at top
  fill(0.722, 0.537, 0.227, 0.88);
  stroke(0.137, 0.122, 0.106, 0.9);
  strokeWeight(2.0);
  triangle(cx - 34, cy - R, cx + 34, cy - R, cx, cy - R - 46);
  noFill();
  circle(cx, cy - R - 54, 18);
}