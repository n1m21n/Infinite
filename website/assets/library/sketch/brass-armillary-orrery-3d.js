// Brass Armillary Orrery 3D - Infinite Library (Sketch 3D)
param("segments", 28, 16, 40);
param("tilt", 0.41, 0.1, 0.7);
param("spin", 0.35, 0.05, 1.0);

function draw(t) {
  const segs = Math.floor(segments);

  push();
  rotateX(0.32 + 0.05 * sin(t * 0.5));
  rotateY(0.55 + t * spin * 0.22);

  // Turned dark ebony pedestal base
  push();
  translate(0, -1.08, 0);
  fill(0.12, 0.12, 0.14);
  box(0.92, 0.08, 0.92);
  translate(0, 0.09, 0);
  fill(0.18, 0.17, 0.19);
  box(0.58, 0.10, 0.58);
  translate(0, 0.18, 0);
  fill(0.24, 0.22, 0.20);
  box(0.14, 0.32, 0.14);
  pop();

  // Outer verdigris-patinated meridian ring (segmented)
  const rOuter = 0.92;
  for (let i = 0; i < segs; i++) {
    const a = (i * TAU) / segs;
    push();
    translate(0, 0.12, 0);
    rotateZ(a);
    translate(rOuter, 0, 0);
    fill(0.29, 0.42, 0.31);
    box(0.06, 0.22, 0.10);
    pop();
  }

  // Horizontal brass horizon ring
  for (let i = 0; i < segs; i++) {
    const a = (i * TAU) / segs;
    push();
    translate(0, 0.12, 0);
    rotateY(a);
    translate(rOuter * 1.03, 0, 0);
    fill(0.83, 0.66, 0.31);
    box(0.14, 0.04, 0.24);
    pop();
  }

  // Tilted ecliptic cinnabar-gold band
  push();
  translate(0, 0.12, 0);
  rotateZ(tilt);
  rotateY(t * spin * 0.45);
  for (let i = 0; i < segs; i++) {
    const a = (i * TAU) / segs;
    push();
    rotateY(a);
    translate(rOuter * 0.78, 0, 0);
    fill(i % 4 === 0 ? 0.74 : 0.86, i % 4 === 0 ? 0.28 : 0.70, i % 4 === 0 ? 0.20 : 0.34);
    box(0.05, 0.12, 0.18);
    pop();
  }
  pop();

  // Inner equatorial brass gimbal ring
  push();
  translate(0, 0.12, 0);
  rotateX(tilt * 1.2 + t * spin * 0.35);
  for (let i = 0; i < segs; i++) {
    const a = (i * TAU) / segs;
    push();
    rotateZ(a);
    translate(rOuter * 0.58, 0, 0);
    fill(0.91, 0.77, 0.44);
    box(0.045, 0.15, 0.07);
    pop();
  }
  pop();

  // Polar axis spindle + central golden sun sphere
  push();
  translate(0, 0.12, 0);
  rotateZ(tilt);
  fill(0.68, 0.54, 0.25);
  box(0.03, 1.88, 0.03);
  fill(0.95, 0.80, 0.40);
  sphere(0.22);
  pop();

  pop();
}
