// Diagrid Concrete Coffer 3D - Infinite Library (Sketch 3D)
param("ribs", 6, 4, 9);
param("depth", 0.28, 0.12, 0.48);
param("drift", 0.30, 0.0, 1.0);

function draw(t) {
  rotateX(0.58 + sin(t * 0.35) * 0.06 * drift);
  rotateY(0.55 + t * 0.14 * drift);

  const n = floor(ribs);
  const span = 2.0;
  const step = span / n;

  // Backing concrete slab
  push();
  translate(0, 0, -depth * 0.55);
  fill(0.22, 0.19, 0.16);
  box(span + 0.18, span + 0.18, 0.10);
  pop();

  // Warm amber clerestory aperture slit
  push();
  translate(0, span * 0.56, -depth * 0.18);
  fill(0.86, 0.49, 0.22);
  box(span * 0.55, 0.12, 0.18);
  pop();

  // Diagrid coffer ribs (+45 deg and -45 deg)
  for (let d = -n + 1; d < n; d++) {
    const offset = d * step * 0.72;
    const len = span * 1.18 - abs(offset) * 0.85;
    if (len > 0.25) {
      push();
      rotateZ(PI * 0.25);
      translate(0, offset, 0);
      fill(0.56, 0.50, 0.43);
      box(len, 0.065, depth);
      pop();

      push();
      rotateZ(-PI * 0.25);
      translate(0, offset, 0);
      fill(0.49, 0.44, 0.37);
      box(len, 0.065, depth);
      pop();
    }
  }

  // Perimeter concrete ring beam
  const bOff = span * 0.52;
  fill(0.68, 0.62, 0.54);
  for (let s = 0; s < 4; s++) {
    push();
    rotateZ(s * PI * 0.5);
    translate(0, bOff, 0);
    box(span + 0.16, 0.12, depth * 1.18);
    pop();
  }

  // Four cantilevered concrete piers
  fill(0.38, 0.34, 0.29);
  for (let px = -1; px <= 1; px += 2) {
    for (let py = -1; py <= 1; py += 2) {
      push();
      translate(px * bOff, py * bOff, -0.58);
      box(0.18, 0.18, 1.05);
      pop();
    }
  }
}