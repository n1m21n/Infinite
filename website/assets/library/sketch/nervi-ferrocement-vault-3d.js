// Nervi Ferrocement Vault 3D - Infinite Library (Sketch 3D)
param("ribs", 18, 12, 24);
param("rings", 8, 5, 11);
param("rise", 1.15, 0.7, 1.5);

function draw(t) {
  const yaw = 0.38 + sin(t * 0.22) * 0.14;
  rotateY(yaw);
  rotateX(0.24);

  // Dark slate architectural plinth
  push();
  translate(0, -1.10, 0);
  fill(0.18, 0.19, 0.21);
  box(3.8, 0.14, 3.8);
  pop();

  // Perimeter buttress piers around circular ring
  const R = 1.65;
  for (let i = 0; i < ribs; i++) {
    const a = (i / ribs) * 2.0 * PI;
    const px = cos(a) * R;
    const pz = sin(a) * R;
    push();
    translate(px, -0.78, pz);
    rotateY(-a);
    rotateZ(0.22);
    fill(0.714, 0.384, 0.282); // Terracotta Roman pier accent
    box(0.08, 0.65, 0.12);
    pop();
  }

  // Intersecting clockwise & counter-clockwise ferrocement lamella ribs
  for (let r = 0; r < rings; r++) {
    const u0 = r / rings;
    const u1 = (r + 1) / rings;
    const uMid = (u0 + u1) * 0.5;
    const rad = R * (1.0 - uMid * 0.78);
    const y = -0.52 + rise * sin(uMid * PI * 0.52) * 1.15;
    const nextRad = R * (1.0 - u1 * 0.78);
    const nextY = -0.52 + rise * sin(u1 * PI * 0.52) * 1.15;

    // Circumferential precast compression ring
    for (let i = 0; i < ribs; i++) {
      const a = (i / ribs) * 2.0 * PI;
      const rx = cos(a) * rad;
      const rz = sin(a) * rad;

      // Spiral rib A (+twist)
      push();
      translate(rx, y, rz);
      rotateY(-a + 0.55);
      rotateZ(-0.42 * (1.0 - uMid * 0.5));
      const shade = 0.78 + 0.14 * uMid;
      fill(shade * 0.96, shade * 0.94, shade * 0.90);
      box(0.055, 0.24 * (1.0 - uMid * 0.35), 0.075);
      pop();

      // Spiral rib B (-twist)
      push();
      translate(rx, y, rz);
      rotateY(-a - 0.55);
      rotateZ(-0.42 * (1.0 - uMid * 0.5));
      fill(shade * 0.88, shade * 0.86, shade * 0.83);
      box(0.055, 0.24 * (1.0 - uMid * 0.35), 0.075);
      pop();
    }
  }

  // Central travertine oculus compression ring
  push();
  translate(0, -0.52 + rise * 1.12, 0);
  rotateX(PI * 0.5);
  fill(0.847, 0.839, 0.816);
  torus(0.38, 0.055);
  pop();

  // Inner acoustic oculus lantern ribs
  for (let i = 0; i < 12; i++) {
    const a = (i / 12) * 2.0 * PI;
    push();
    translate(cos(a) * 0.24, -0.52 + rise * 1.18, sin(a) * 0.24);
    rotateY(-a);
    fill(0.714, 0.384, 0.282);
    box(0.28, 0.04, 0.04);
    pop();
  }
}
