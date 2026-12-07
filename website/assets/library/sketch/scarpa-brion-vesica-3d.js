// Scarpa Brion Vesica 3D - Infinite Library (Sketch 3D)
param("steps", 5, 3, 8);
param("aperture", 0.24, 0.08, 0.45);
param("orbit", 0.18, 0.0, 0.6);

function draw(t) {
  push();
  rotateX(0.42 + 0.04 * sin(t * 0.4));
  rotateY(0.55 + t * orbit * 0.35);

  // Dark reflection pool base
  push();
  translate(0, -0.78, 0);
  fill(0.08, 0.13, 0.17);
  box(2.8, 0.08, 2.8);
  pop();

  // Outer stepped concrete perimeter plinth
  const nSteps = Math.floor(steps);
  for (let s = 0; s < nSteps; s++) {
    const u = s / nSteps;
    const hStep = 0.09;
    const y = -0.70 + s * hStep;
    const tone = 0.72 - u * 0.14;
    push();
    translate(-0.75 + s * 0.08, y, -0.55);
    fill(tone * 0.96, tone * 0.92, tone * 0.85);
    box(1.35 - s * 0.16, hStep, 0.42);
    pop();
  }

  // Twin board-formed concrete portal walls with vertical light slit
  const gap = aperture;
  push();
  translate(-0.55 - gap * 0.5, 0.05, -0.25);
  fill(0.76, 0.73, 0.68);
  box(0.88, 1.48, 0.22);
  pop();

  push();
  translate(0.55 + gap * 0.5, 0.05, -0.25);
  fill(0.72, 0.69, 0.64);
  box(0.88, 1.48, 0.22);
  pop();

  // Stepped gradoni cornice beam spanning the portal
  for (let g = 0; g < 3; g++) {
    push();
    translate(0, 0.68 + g * 0.09, -0.25 + g * 0.04);
    fill(0.68 - g * 0.06, 0.65 - g * 0.06, 0.60 - g * 0.06);
    box(1.95 - g * 0.24, 0.08, 0.30);
    pop();
  }

  // Interlocking vesica piscis bronze-rimmed aperture rings
  for (let side = -1; side <= 1; side += 2) {
    push();
    translate(side * 0.28, -0.05, 0.28);
    rotateX(0.06 * side);
    // Concrete ring frame built from 16 segments
    const segs = 16;
    const rad = 0.44;
    for (let i = 0; i < segs; i++) {
      const a = (i / segs) * TAU;
      push();
      translate(cos(a) * rad, sin(a) * rad, 0);
      rotateZ(a);
      fill(side < 0 ? 0.69 : 0.48, side < 0 ? 0.52 : 0.39, side < 0 ? 0.38 : 0.24);
      box(0.07, 0.20, 0.11);
      pop();
    }
    pop();
  }

  // Tilted carved limestone tablet in foreground gravel court
  push();
  translate(-0.22, -0.66, 0.72);
  rotateX(-0.24);
  rotateY(0.28);
  fill(0.82, 0.79, 0.73);
  box(0.68, 0.07, 0.52);
  // Bronze oculus inlay
  translate(0, 0.04, 0);
  fill(0.55, 0.42, 0.24);
  cylinder(0.09, 0.03, 18);
  pop();

  pop();
}