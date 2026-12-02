// Penrose Rhombus Vault 3D - Infinite Library (Sketch 3D)
param("petals", 5, 5, 10);
param("tiers", 4, 2, 6);
param("orbit", 0.18, 0.0, 0.6);

function draw(t) {
  scale(0.64);
  rotateY(0.35 + t * orbit);
  rotateX(0.22);

  // Dark basalt floor & brass inlay ring
  push();
  translate(0, -1.25, 0);
  fill(0.14, 0.15, 0.18);
  cylinder(1.85, 0.12);
  translate(0, 0.07, 0);
  rotateX(PI * 0.5);
  fill(0.78, 0.62, 0.32);
  torus(1.42, 0.02);
  pop();

  const nPetals = floor(petals);
  const nTiers = floor(tiers);

  // Five-fold aperiodic rhombic ribs rising to oculus
  for (let tier = 0; tier < nTiers; tier++) {
    const r0 = 1.42 - tier * 0.28;
    const r1 = r0 - 0.28;
    const y0 = -1.18 + tier * 0.58;
    const y1 = y0 + 0.58;
    const rotOffset = (tier % 2 === 1 ? PI / nPetals : 0);

    for (let k = 0; k < nPetals; k++) {
      const a = rotOffset + (k * TAU) / nPetals;
      const midR = (r0 + r1) * 0.5;
      const midY = (y0 + y1) * 0.5;

      // Primary warm travertine rib
      push();
      rotateY(a);
      translate(midR, midY, 0);
      rotateZ(0.46);
      fill(0.86 - tier * 0.05, 0.80 - tier * 0.05, 0.70 - tier * 0.04);
      box(0.08, 0.72, 0.16);
      pop();

      // Secondary diagonal diamond cross-brace
      push();
      rotateY(a + PI / (nPetals * 2));
      translate(midR * 0.94, midY, 0);
      rotateX(0.35);
      rotateZ(0.38);
      fill(0.24, 0.27, 0.32);
      box(0.05, 0.66, 0.07);
      pop();

      // Brass structural node sphere
      push();
      rotateY(a);
      translate(r1, y1, 0);
      fill(0.82, 0.64, 0.30);
      sphere(0.065);
      pop();
    }
  }

  // Suspended oculus ring at crown
  push();
  translate(0, -1.18 + nTiers * 0.58, 0);
  rotateX(PI * 0.5);
  fill(0.84, 0.68, 0.34);
  torus(0.32, 0.032);
  pop();
}