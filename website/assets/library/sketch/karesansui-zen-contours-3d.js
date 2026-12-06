// Karesansui Zen Contours 3D - Infinite Library (Sketch 3D)
param("rings", 16, 8, 24);
param("ripple", 0.04, 0.0, 0.12);
param("spin", 0.10, 0.0, 0.4);

function draw(t) {
  rotateX(0.76);
  rotateZ(t * spin + 0.52);

  // Dark cedar timber veranda frame
  push();
  translate(0, 0, -0.44);
  fill(0.18, 0.13, 0.09);
  box(2.75, 2.75, 0.08);
  pop();

  // Pale granite gravel bed
  push();
  translate(0, 0, -0.38);
  fill(0.76, 0.74, 0.69);
  box(2.48, 2.48, 0.04);
  pop();

  // Concentric raked gravel contour ridges around primary island
  const nRings = Math.floor(rings);
  for (let r = 0; r < nRings; r++) {
    const u = r / max(1, nRings - 1);
    const rad = 0.28 + u * 0.92;
    const segs = 28;
    const wave = Math.sin(t * 0.8 - r * 0.55) * ripple;
    for (let s = 0; s < segs; s++) {
      const a = (s / segs) * Math.PI * 2;
      const px = -0.22 + Math.cos(a) * rad;
      const py = 0.12 + Math.sin(a) * rad * 0.88;
      if (Math.abs(px) > 1.15 || Math.abs(py) > 1.15) continue;
      push();
      translate(px, py, -0.34 + wave);
      rotateZ(a);
      const tone = 0.72 + 0.14 * (r % 2);
      fill(tone, tone - 0.02, tone - 0.06);
      box(0.032, (Math.PI * 2 * rad) / segs * 0.92, 0.028);
      pop();
    }
  }

  // Asymmetric faceted basalt rock island cluster + moss collar
  const rocks = [
    [-0.22, 0.12, -0.14, 0.34, 0.26, 0.46, 0.22],
    [-0.44, 0.02, -0.22, 0.20, 0.18, 0.28, -0.45],
    [0.58, -0.42, -0.21, 0.26, 0.22, 0.30, 0.68],
    [0.72, -0.28, -0.26, 0.16, 0.15, 0.19, -0.20]
  ];
  for (let i = 0; i < rocks.length; i++) {
    const rk = rocks[i];
    // Moss collar
    push();
    translate(rk[0], rk[1], -0.34);
    fill(0.28, 0.33, 0.15);
    cylinder(rk[3] * 0.85, 0.04);
    pop();

    // Basalt stone body
    push();
    translate(rk[0], rk[1], rk[2]);
    rotateZ(rk[6]);
    rotateX(0.14 * (i % 2 === 0 ? 1 : -1));
    fill(0.20, 0.20, 0.19);
    box(rk[3], rk[4], rk[5]);
    pop();
  }
}