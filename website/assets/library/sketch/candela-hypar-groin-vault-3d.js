// Candela Hypar Groin Vault 3D - Infinite Library (Sketch 3D)
param("petals", 8, 6, 10);
param("spin", 0.16, 0.0, 0.5);
param("pitch", 0.68, 0.3, 0.95);

function draw(t) {
  rotateX(pitch);
  rotateZ(t * spin + 0.35);

  // Terrazzo & slate circular plaza plinth
  push();
  translate(0, 0, -0.76);
  fill(0.16, 0.18, 0.20);
  cylinder(1.38, 0.08);
  pop();

  const nPetals = Math.floor(petals);
  const rings = 9;
  const arcs = 7;

  // Eight intersecting thin-shell concrete hypar petals
  for (let p = 0; p < nPetals; p++) {
    const baseA = (p / nPetals) * TAU;
    push();
    rotateZ(baseA);

    for (let r = 0; r < rings; r++) {
      const u = (r + 0.5) / rings; // radial 0..1
      const rad = 0.16 + u * 0.98;
      // Hypar arch profile rising toward outer cantilevered lip
      const archRise = 0.56 * Math.sin(u * Math.PI * 0.85) + 0.18 * u * u;

      for (let a = -arcs; a <= arcs; a++) {
        const v = a / arcs; // -1..1 across petal width
        const halfSpread = (Math.PI / nPetals) * (0.25 + 0.75 * u);
        const theta = v * halfSpread;
        const z = -0.35 + archRise - 0.34 * v * v * (0.35 + 0.65 * u);

        const px = Math.cos(theta) * rad;
        const py = Math.sin(theta) * rad;

        push();
        translate(px, py, z);
        rotateZ(theta);
        rotateY(-0.35 * Math.cos(u * Math.PI));
        // Warm whitewashed shell concrete
        const shade = 0.86 + 0.06 * (1.0 - Math.abs(v));
        fill(shade, shade - 0.02, shade - 0.05);
        box(0.13, 0.11 * (0.35 + 0.65 * u), 0.028);
        pop();
      }
    }

    // Dark steel glazing mullion under each groin
    for (let m = -2; m <= 2; m++) {
      const ma = m * (Math.PI / (nPetals * 3.2));
      const mr = 0.86;
      push();
      translate(Math.cos(ma) * mr, Math.sin(ma) * mr, -0.46);
      fill(0.14, 0.16, 0.18);
      box(0.022, 0.022, 0.52);
      pop();
    }

    pop();
  }

  // Central oculus compression ring
  push();
  translate(0, 0, -0.34);
  fill(0.28, 0.30, 0.32);
  torus(0.16, 0.028);
  pop();
}