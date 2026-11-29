// Chandigarh Brise Soleil 3D - Infinite Library (Sketch 3D)
param("cols", 9, 5, 13);
param("rows", 4, 2, 6);
param("canopy_lift", 0.32, 0.1, 0.6);

function draw(t) {
  push();
  rotateY(-0.36 + 0.08 * sin(t * 0.25));
  rotateX(0.14);

  // Dark reflecting pool plinth
  push();
  translate(0, -1.05, 0);
  fill(0.14, 0.22, 0.24);
  box(3.8, 0.08, 2.4);
  pop();

  // Rear sun-drenched concrete facade wall
  push();
  translate(-0.1, -0.15, -0.35);
  fill(0.56, 0.47, 0.37);
  box(2.7, 1.55, 0.14);
  pop();

  // Deep brise-soleil sun-breaker grid cells
  const cCount = floor(cols);
  const rCount = floor(rows);
  const spanW = 2.55;
  const spanH = 1.35;
  const cw = spanW / cCount;
  const rh = spanH / rCount;

  // Vertical fins
  for (let i = 0; i <= cCount; i++) {
    const x = -0.1 - spanW * 0.5 + i * cw;
    push();
    translate(x, -0.15, -0.08);
    fill(0.86, 0.78, 0.64);
    box(0.055, spanH + 0.06, 0.48);
    pop();
  }

  // Horizontal sun-breaker shelves
  for (let j = 0; j <= rCount; j++) {
    const y = -0.15 - spanH * 0.5 + j * rh;
    push();
    translate(-0.1, y, -0.08);
    fill(0.82, 0.73, 0.58);
    box(spanW + 0.06, 0.055, 0.48);
    pop();
  }

  // Sculptural parabolic canopy roof (Chandigarh Assembly portico)
  const segs = 18;
  for (let k = 0; k < segs; k++) {
    const u = k / (segs - 1) - 0.5;
    const x = 0.65 + u * 1.5;
    const y = 0.62 + canopy_lift * (u * u * 3.8);
    const tilt = atan2(canopy_lift * u * 7.6, 1.5);
    push();
    translate(x, y, 0.35);
    rotateZ(tilt);
    fill(0.88, 0.80, 0.67);
    box(0.14, 0.09, 1.25);
    pop();
  }

  // Massive sculptural concrete piers supporting the canopy
  for (let p = 0; p < 3; p++) {
    push();
    translate(0.15 + p * 0.52, -0.18, 0.35);
    fill(0.75, 0.66, 0.54);
    box(0.11, 1.65, 0.62);
    pop();
  }
  pop();
}