// Utzon Spherical Vault 3D - Infinite Library (Sketch 3D)
param("ribs", 11, 7, 17);
param("shells", 3, 2, 4);
param("spread", 0.95, 0.5, 1.4);

function draw(t) {
  const yaw = 0.35 + sin(t * 0.25) * 0.12;
  rotateY(yaw);
  rotateX(0.18);

  // Dark harbor podium plinth
  push();
  translate(0, -1.15, 0);
  fill(0.16, 0.18, 0.21);
  box(3.8, 0.16, 2.8);
  pop();

  // Nested spherical sail shells
  for (let s = 0; s < shells; s++) {
    const zBase = (s - (shells - 1) * 0.5) * 0.85;
    const scaleS = 1.0 - s * 0.14;

    push();
    translate(0, -0.95, zBase);

    // Pedestal convergence pier
    fill(0.32, 0.30, 0.27);
    box(0.42 * scaleS, 0.34, 0.34);

    // Radiating precast concrete fan ribs along spherical meridian
    for (let r = 0; r < ribs; r++) {
      const u = r / (ribs - 1);
      const fanAngle = (u - 0.5) * spread;
      const segs = 7;

      for (let k = 0; k < segs; k++) {
        const kv = (k + 0.5) / segs;
        const archR = 1.85 * scaleS * (0.88 + 0.14 * (1.0 - abs(u - 0.5) * 2.0));
        const theta = kv * 1.18;
        const px = sin(fanAngle) * archR * sin(theta) * 0.75;
        const py = archR * (1.0 - cos(theta)) * 1.12;
        const pz = cos(fanAngle) * archR * sin(theta) * 0.42;

        push();
        translate(px, py, pz);
        rotateZ(-fanAngle * 0.72);
        rotateX(-theta * 0.65);

        // Alternating warm glazed cream shell & cool shadowed concrete coffer
        const shade = 0.68 + 0.20 * kv - 0.08 * (r % 2);
        fill(shade * 0.96, shade * 0.94, shade * 0.89);
        box(0.11 * scaleS, 0.28 * scaleS, 0.08 + 0.04 * (1.0 - kv));
        pop();
      }

      // Bronze post-tension anchor lug at rib tip
      const tipTheta = 1.18;
      const archR = 1.85 * scaleS * (0.88 + 0.14 * (1.0 - abs(u - 0.5) * 2.0));
      push();
      translate(
        sin(fanAngle) * archR * sin(tipTheta) * 0.75,
        archR * (1.0 - cos(tipTheta)) * 1.12,
        cos(fanAngle) * archR * sin(tipTheta) * 0.42
      );
      fill(0.55, 0.44, 0.28);
      box(0.06, 0.06, 0.10);
      pop();
    }
    pop();
  }
}
