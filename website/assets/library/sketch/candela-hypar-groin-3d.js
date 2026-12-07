// Candela Hypar Groin 3D - Infinite Library (Sketch 3D)
param("petals", 8, 5, 10);
param("arch", 0.78, 0.45, 1.15);
param("spin", 0.22, 0.0, 0.6);

function draw(t) {
  push();
  rotateX(0.46 + 0.05 * sin(t * 0.35));
  rotateY(0.38 + t * spin * 0.3);

  // Circular terrazzo plinth
  push();
  translate(0, -0.78, 0);
  fill(0.18, 0.21, 0.26);
  cylinder(1.55, 0.08, 32);
  pop();

  const nPetals = Math.floor(petals);
  const ribs = 10;
  for (let p = 0; p < nPetals; p++) {
    const baseA = (p / nPetals) * TAU;
    push();
    rotateY(baseA);

    // Hyperbolic paraboloid ruled shell ribs per petal
    for (let i = 0; i < ribs; i++) {
      const u = i / (ribs - 1);
      const r = 0.16 + u * 1.12;
      const yCrown = arch * (1.0 - 0.55 * u) - 0.55 + 0.32 * sin(u * PI);
      const halfSpan = 0.08 + u * 0.38;

      // Left & right hypar wing plates
      for (let side = -1; side <= 1; side += 2) {
        push();
        translate(r, yCrown - u * 0.14, side * halfSpan * 0.5);
        rotateZ(-0.22 * u);
        rotateX(side * 0.32 * (1.0 - u * 0.35));
        const shade = 0.88 - 0.16 * u;
        fill(shade * 0.96, shade * 0.94, shade * 0.90);
        box(0.13, 0.045, halfSpan);
        pop();
      }
    }

    // Structural groin rib spine
    for (let i = 0; i < 8; i++) {
      const u = i / 7;
      const r = 0.16 + u * 1.08;
      const y = arch * (1.0 - 0.58 * u) - 0.52 + 0.28 * sin(u * PI);
      push();
      translate(r, y, 0);
      rotateZ(-0.26 * u);
      fill(0.24, 0.28, 0.36);
      box(0.16, 0.075, 0.075);
      pop();
    }

    // Deep-cobalt clerestory glass fin under each petal
    push();
    translate(1.16, -0.52, 0);
    fill(0.17, 0.35, 0.62);
    box(0.05, 0.48, 0.42);
    pop();

    pop();
  }

  // Central tension oculus ring
  push();
  translate(0, arch - 0.52, 0);
  fill(0.86, 0.83, 0.76);
  cylinder(0.22, 0.09, 24);
  pop();

  pop();
}