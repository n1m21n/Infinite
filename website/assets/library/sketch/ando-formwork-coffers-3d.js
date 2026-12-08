// Ando Formwork Coffers 3D - Infinite Library (Sketch 3D)
param("bays", 5, 3, 8);
param("slit", 0.16, 0.05, 0.40);
param("drift", 0.25, 0.0, 1.0);

function draw(t) {
  push();
  scale(0.72);
  rotateX(0.28 + 0.04 * sin(t * 0.35 * drift));
  rotateY(-0.24 + 0.14 * sin(t * 0.28 * drift));

  // Dark basalt sanctuary floor plinth
  push();
  translate(0, -1.05, 0);
  fill(0.14, 0.15, 0.16);
  box(3.2, 0.12, 2.4);
  pop();

  // Monumental fair-faced concrete back wall (left & right wings framing a light slit)
  const nBays = Math.floor(bays);
  const wallH = 1.95;
  const wingW = 1.18;
  const gap = slit;

  for (let side = -1; side <= 1; side += 2) {
    const wx = side * (gap * 0.5 + wingW * 0.5);
    push();
    translate(wx, -0.02, -0.25);
    fill(0.62, 0.61, 0.58);
    box(wingW, wallH, 0.22);
    pop();

    // Formwork panel seam ribs & recessed tie-rod cones
    for (let r = 0; r < 3; r++) {
      const py = -0.68 + r * 0.66;
      push();
      translate(wx, py, -0.13);
      fill(0.42, 0.42, 0.40);
      box(wingW * 0.98, 0.022, 0.02);
      pop();

      for (let c = 0; c < 3; c++) {
        const px = wx - wingW * 0.34 + c * (wingW * 0.34);
        push();
        translate(px, py + 0.30, -0.12);
        rotateX(PI * 0.5);
        fill(0.25, 0.25, 0.24);
        cylinder(0.026, 0.03, 12);
        pop();
      }
    }
  }

  // Warm sunlight slit beam piercing through the aperture
  push();
  translate(0, 0.0, 0.28);
  fill(0.95, 0.89, 0.74);
  box(gap * 0.85, 0.03, 1.35);
  pop();

  // Cantilevered coffered ceiling baffles casting rhythmic shadows
  for (let i = 0; i < nBays; i++) {
    const u = i / max(1, nBays - 1) - 0.5;
    const z = -0.2 + u * 1.15;
    push();
    translate(0, 0.94, z);
    fill(0.50, 0.49, 0.47);
    box(2.75, 0.14, 0.10);
    pop();
  }

  // Architectural side colonnade fins
  for (let i = 0; i < 4; i++) {
    const z = -0.05 + i * 0.36;
    push();
    translate(-1.26, -0.02, z);
    fill(0.46, 0.46, 0.44);
    box(0.14, wallH, 0.12);
    pop();
  }

  pop();
}
