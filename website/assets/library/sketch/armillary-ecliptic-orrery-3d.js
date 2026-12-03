// Armillary Ecliptic Orrery 3D - Infinite Library (Sketch 3D)
param("spin", 0.38, 0.0, 1.5);
param("tilt", 0.41, 0.1, 0.8);
param("sizeScale", 1.0, 0.6, 1.5);

function draw(t) {
  scale(sizeScale);
  rotateY(t * 0.22 * spin);
  rotateX(0.28);

  // Burnished brass central sun sphere
  fill(0.86, 0.66, 0.24);
  sphere(0.28);

  // Polar axis spindle
  push();
  rotateZ(tilt);
  fill(0.26, 0.21, 0.16);
  cylinder(0.025, 2.35);

  // Outer meridian bronze ring (segmented torus arc)
  const segs = 32;
  const rMer = 1.12;
  for (let i = 0; i < segs; i++) {
    const a = (i / segs) * TAU;
    push();
    rotateZ(a);
    translate(rMer, 0, 0);
    fill(0.24, 0.19, 0.15);
    box(0.055, 0.24, 0.09);
    pop();
  }

  // Tilted equatorial brass ring
  push();
  rotateX(PI * 0.5);
  rotateY(t * 0.45 * spin);
  const rEq = 0.96;
  for (let i = 0; i < segs; i++) {
    const a = (i / segs) * TAU;
    push();
    rotateZ(a);
    translate(rEq, 0, 0);
    fill(0.78, 0.59, 0.22);
    box(0.045, 0.21, 0.075);
    pop();
  }
  pop();

  // Graduated ecliptic band with 12 zodiac blocks
  push();
  rotateX(PI * 0.5 + 0.41);
  rotateZ(t * -0.30 * spin);
  const rEc = 0.82;
  for (let i = 0; i < 24; i++) {
    const a = (i / 24) * TAU;
    push();
    rotateZ(a);
    translate(rEc, 0, 0);
    fill(i % 2 === 0 ? 0.82 : 0.34, i % 2 === 0 ? 0.63 : 0.26, i % 2 === 0 ? 0.25 : 0.18);
    box(0.04, 0.22, 0.14);
    pop();
  }
  pop();

  // Inner colure ring
  push();
  rotateY(PI * 0.5 + t * 0.28 * spin);
  const rCol = 0.66;
  for (let i = 0; i < 24; i++) {
    const a = (i / 24) * TAU;
    push();
    rotateZ(a);
    translate(rCol, 0, 0);
    fill(0.68, 0.52, 0.22);
    box(0.035, 0.18, 0.055);
    pop();
  }
  pop();

  // Three orbiting planetary nodes
  for (let p = 0; p < 3; p++) {
    const pr = 0.46 + p * 0.20;
    const pa = t * (0.85 - p * 0.22) * spin + p * 2.1;
    push();
    rotateY(pa);
    rotateX(0.35 * (p - 1));
    translate(pr, 0, 0);
    fill(p === 0 ? 0.22 : (p === 1 ? 0.85 : 0.90), p === 0 ? 0.38 : (p === 1 ? 0.42 : 0.86), p === 0 ? 0.58 : (p === 1 ? 0.24 : 0.78));
    sphere(0.065 + p * 0.015);
    pop();
  }

  pop();
}