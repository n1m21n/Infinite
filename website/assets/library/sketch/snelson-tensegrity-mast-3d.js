// Snelson Tensegrity Mast 3D - Infinite Library (Sketch 3D)
param("tiers", 6, 3, 8);
param("twist", 0.58, 0.3, 1.0);
param("orbit", 0.20, 0.0, 0.6);

function draw(t) {
  scale(0.68);
  rotateY(0.45 + t * orbit);
  rotateX(0.24);

  const nTiers = floor(tiers);
  const tierH = 0.54;
  const baseY = -nTiers * tierH * 0.45;

  // Architectural slate plinth
  push();
  translate(0, baseY - 0.18, 0);
  fill(0.18, 0.20, 0.23);
  cylinder(1.55, 0.16);
  translate(0, 0.09, 0);
  fill(0.55, 0.58, 0.63);
  cylinder(1.42, 0.03);
  pop();

  for (let k = 0; k < nTiers; k++) {
    const r = 0.88 * pow(0.89, k);
    const y0 = baseY + k * tierH;
    const rot0 = k * 0.52 * twist;
    const strutLen = tierH * 1.48;

    for (let i = 0; i < 3; i++) {
      const a = rot0 + i * (TAU / 3);
      const px = cos(a) * r * 0.55;
      const pz = sin(a) * r * 0.55;

      // Brushed aluminum compression strut
      push();
      translate(px, y0 + tierH * 0.55, pz);
      rotateY(-a);
      rotateZ(0.54 * twist);
      rotateX(0.26);
      fill(0.84, 0.87, 0.91);
      cylinder(0.042 * pow(0.94, k), strutLen);

      // Machined dark steel end-caps
      fill(0.28, 0.31, 0.36);
      push();
      translate(0, strutLen * 0.5, 0);
      sphere(0.052 * pow(0.94, k));
      pop();
      push();
      translate(0, -strutLen * 0.5, 0);
      sphere(0.052 * pow(0.94, k));
      pop();
      pop();

      // Fine vertical-diagonal steel tension cable
      const cAng = a + 0.35;
      push();
      translate(cos(cAng) * r * 0.65, y0 + tierH * 0.5, sin(cAng) * r * 0.65);
      rotateY(-cAng);
      rotateZ(-0.18);
      fill(0.45, 0.50, 0.56);
      cylinder(0.009, tierH * 1.12);
      pop();
    }

    // Horizontal tension ring at tier crown
    push();
    translate(0, y0 + tierH * 0.95, 0);
    rotateX(PI * 0.5);
    fill(0.52, 0.57, 0.64);
    torus(r * 0.62, 0.009);
    pop();
  }
}