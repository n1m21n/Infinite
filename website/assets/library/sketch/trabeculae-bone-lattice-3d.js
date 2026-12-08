// Trabeculae Bone Lattice 3D - Infinite Library (Sketch 3D)
param("tiers", 4, 3, 6);
param("porosity", 0.42, 0.2, 0.7);
param("drift", 0.28, 0.0, 1.0);

function draw(t) {
  push();
  scale(0.70);
  rotateX(0.32 + 0.06 * sin(t * 0.30 * drift));
  rotateY(-0.42 + t * 0.24 * drift);

  // Dark slate museum plinth
  push();
  translate(0, -1.32, 0);
  fill(0.12, 0.13, 0.16);
  cylinder(1.55, 0.12, 24);
  pop();

  const nT = Math.floor(tiers);
  const rings = 6;
  const hSpan = 2.1;

  for (let i = 0; i < nT; i++) {
    const v = i / max(1, nT - 1);
    const y = -0.95 + v * hSpan;
    // Hourglass cancellous stress envelope
    const waist = 0.62 + 0.48 * pow(2.0 * v - 1.0, 2.0);
    const rRing = 0.88 * waist;

    for (let j = 0; j < rings; j++) {
      const a = (j / rings) * TAU + i * 0.52;
      const x = cos(a) * rRing;
      const z = sin(a) * rRing;

      // Porous trabecular junction node
      push();
      translate(x, y, z);
      fill(0.87, 0.84, 0.79);
      sphere(0.11 * (1.15 - porosity * 0.35), 12, 10);
      pop();

      // Diagonal load-bearing trabecular strut to next tier
      if (i < nT - 1) {
        const v2 = (i + 1) / max(1, nT - 1);
        const y2 = -0.95 + v2 * hSpan;
        const w2 = 0.62 + 0.48 * pow(2.0 * v2 - 1.0, 2.0);
        const a2 = ((j + 1) / rings) * TAU + (i + 1) * 0.52;
        const x2 = cos(a2) * 0.88 * w2;
        const z2 = sin(a2) * 0.88 * w2;

        const mx = (x + x2) * 0.5;
        const my = (y + y2) * 0.5;
        const mz = (z + z2) * 0.5;
        const dx = x2 - x;
        const dy = y2 - y;
        const dz = z2 - z;
        const len = sqrt(dx * dx + dy * dy + dz * dz);

        push();
        translate(mx, my, mz);
        rotateY(-atan2(dz, dx));
        rotateZ(-acos(max(-1.0, min(1.0, dy / max(0.001, len)))));
        fill(0.82, 0.79, 0.73);
        cylinder(0.055 * (1.2 - porosity * 0.4), len, 10);
        pop();
      }

      // Inner warm marrow-amber cross-brace
      push();
      translate(x * 0.52, y, z * 0.52);
      rotateY(-a);
      rotateZ(PI * 0.5);
      fill(0.72, 0.54, 0.35);
      cylinder(0.036, rRing * 0.92, 8);
      pop();
    }
  }

  // Central axial trabecular core column
  push();
  translate(0, 0.08, 0);
  fill(0.72, 0.54, 0.35);
  cylinder(0.09, 2.05, 12);
  pop();

  pop();
}
