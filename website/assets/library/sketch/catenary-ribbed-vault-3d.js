// Catenary Ribbed Vault 3D - Infinite Library (Sketch 3D)
param("ribs", 8, 6, 12);
param("archHeight", 1.85, 1.1, 2.4);
param("orbit", 0.16, 0.0, 0.6);

function draw(t) {
  scale(0.65);
  rotateY(0.38 + sin(t * orbit) * 0.45);
  rotateX(0.32);

  const nRibs = floor(ribs);
  const span = 1.65;
  const segs = 12;

  // Travertine stone floor plinth
  push();
  translate(0, -0.92, 0);
  fill(0.24, 0.21, 0.19);
  cylinder(2.15, 0.16);
  translate(0, 0.09, 0);
  fill(0.72, 0.65, 0.56);
  cylinder(1.98, 0.04);
  pop();

  // Radial catenary ribs
  for (let r = 0; r < nRibs; r++) {
    const az = r * (TAU / nRibs);
    for (let s = 0; s < segs; s++) {
      const u0 = s / segs;
      const u1 = (s + 1) / segs;
      const um = 0.5 * (u0 + u1);
      const y0 = -0.82 + archHeight * (1.0 - pow(u0, 1.85));
      const y1 = -0.82 + archHeight * (1.0 - pow(u1, 1.85));
      const ym = 0.5 * (y0 + y1);
      const rad = 0.28 + um * (span - 0.28);
      const dx = (u1 - u0) * (span - 0.28);
      const dy = y1 - y0;
      const segLen = sqrt(dx * dx + dy * dy);
      const pitch = atan2(dy, dx);

      push();
      rotateY(az);
      translate(rad, ym, 0);
      rotateZ(pitch);
      const shade = 0.78 + 0.16 * (1.0 - um);
      fill(0.84 * shade, 0.76 * shade, 0.66 * shade);
      box(segLen * 1.06, 0.11, 0.14);
      pop();
    }

    // Base masonry buttress pier
    push();
    rotateY(az);
    translate(span, -0.76, 0);
    fill(0.58, 0.51, 0.44);
    box(0.26, 0.28, 0.26);
    pop();
  }

  // Concentric transverse bronze/stone tension rings
  const ringU = [0.28, 0.56, 0.82];
  for (let i = 0; i < ringU.length; i++) {
    const u = ringU[i];
    const ry = -0.82 + archHeight * (1.0 - pow(u, 1.85));
    const rr = 0.28 + u * (span - 0.28);
    push();
    translate(0, ry, 0);
    rotateX(PI * 0.5);
    fill(0.62, 0.49, 0.36);
    torus(rr, 0.036);
    pop();
  }

  // Crown oculus keystone ring
  push();
  translate(0, -0.82 + archHeight, 0);
  rotateX(PI * 0.5);
  fill(0.86, 0.78, 0.68);
  torus(0.28, 0.065);
  pop();
}