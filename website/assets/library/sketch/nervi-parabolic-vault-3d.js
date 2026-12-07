// Nervi Parabolic Vault 3D - Infinite Library (Sketch 3D)
param("ribs", 6, 4, 9);
param("span", 2.4, 1.6, 3.0);
param("drift", 0.18, 0.0, 0.5);

function draw(t) {
  const nRibs = Math.floor(ribs);
  const segs = 12;

  push();
  rotateX(0.34 + 0.06 * sin(t * drift));
  rotateY(0.52 + t * drift * 0.28);

  // Sweeping parabolic concrete vault ribs
  for (let r = 0; r < nRibs; r++) {
    const z = -span * 0.5 + (r / max(1, nRibs - 1)) * span;
    const tone = 0.64 + 0.08 * sin(r * 1.3);

    for (let s = 0; s < segs; s++) {
      const u = (s + 0.5) / segs;
      const x = (u - 0.5) * span;
      const y = 0.65 - 1.25 * (x * x) / (span * span * 0.25);
      const slope = -2.5 * x / (span * span * 0.25);
      const ang = atan(slope);

      push();
      translate(x, y, z);
      rotateZ(ang);
      fill(tone, tone * 0.97, tone * 0.92);
      box(span / segs * 1.15, 0.16, 0.11);
      pop();

      // Recessed coffer bay soffit between ribs
      if (r < nRibs - 1) {
        const zMid = z + (span / max(1, nRibs - 1)) * 0.5;
        push();
        translate(x, y + 0.05, zMid);
        rotateZ(ang);
        fill(0.38, 0.39, 0.40);
        box(span / segs * 0.92, 0.05, (span / max(1, nRibs - 1)) * 0.82);
        pop();
      }
    }

    // Warm incandescent sconce uplight at each rib springing
    for (let side = -1; side <= 1; side += 2) {
      push();
      translate(side * span * 0.46, -0.52, z);
      fill(0.98, 0.82, 0.48);
      box(0.08, 0.14, 0.08);
      pop();
    }
  }

  // Stepped concrete side piers
  for (let side = -1; side <= 1; side += 2) {
    for (let r = 0; r < nRibs; r++) {
      const z = -span * 0.5 + (r / max(1, nRibs - 1)) * span;
      push();
      translate(side * span * 0.52, -0.75, z);
      fill(0.48, 0.49, 0.50);
      cylinder(0.085, 0.52, 8);
      pop();
    }
  }

  // Sanded concrete floor slab
  push();
  translate(0, -1.02, 0);
  fill(0.24, 0.25, 0.26);
  box(span * 1.18, 0.06, span * 1.18);
  pop();

  pop();
}