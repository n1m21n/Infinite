// Kahn Salk Courtyard 3D - Infinite Library (Sketch 3D)
param("bays", 5, 3, 7);
param("water_glow", 0.55, 0.2, 1.0);
param("orbit_spd", 0.12, 0.0, 0.4);

function draw(t) {
  push();
  rotateY(0.18 * sin(t * orbit_spd));
  rotateX(0.16);

  // Travertine plaza slab (#C5B79E)
  push();
  translate(0, -1.02, 0);
  fill(0.773, 0.718, 0.620);
  box(4.2, 0.08, 3.6);
  pop();

  // Central axial water channel (#22589C)
  push();
  translate(0, -0.97, 0.0);
  fill(0.133 * water_glow, 0.345 * water_glow, 0.612 * water_glow);
  box(0.24, 0.02, 3.5);
  pop();

  // Flanking channel curbs
  for (let side = -1; side <= 1; side += 2) {
    push();
    translate(side * 0.16, -0.95, 0.0);
    fill(0.84, 0.80, 0.72);
    box(0.08, 0.05, 3.5);
    pop();
  }

  // Mirrored study towers on left and right
  const nBays = floor(bays);
  for (let side = -1; side <= 1; side += 2) {
    const xBase = side * 1.15;
    for (let i = 0; i < nBays; i++) {
      const z = -1.2 + i * (2.4 / max(1, nBays - 1));

      // Concrete tower pier (#9A8E78)
      push();
      translate(xBase, -0.15, z);
      fill(0.604, 0.557, 0.471);
      box(0.72, 1.65, 0.38);
      pop();

      // Cantilevered diagonal study fin facing plaza
      push();
      translate(xBase - side * 0.34, -0.1, z);
      rotateY(side * 0.48);
      fill(0.72, 0.66, 0.56);
      box(0.42, 1.52, 0.08);
      pop();

      // Recessed teak wood shutter bays (#9C5B36) on 2 levels
      for (let lvl = 0; lvl < 2; lvl++) {
        const y = -0.52 + lvl * 0.68;
        push();
        translate(xBase - side * 0.24, y, z + 0.12);
        fill(0.612, 0.357, 0.212);
        box(0.28, 0.46, 0.18);
        pop();
      }
    }

    // Rear laboratory spine wall
    push();
    translate(xBase + side * 0.55, -0.12, 0.0);
    fill(0.52, 0.48, 0.42);
    box(0.32, 1.72, 3.1);
    pop();
  }

  // Horizon monolith / stepped fountainhead at far end
  push();
  translate(0, -0.78, -1.65);
  fill(0.773, 0.718, 0.620);
  box(1.1, 0.42, 0.26);
  pop();

  pop();
}
