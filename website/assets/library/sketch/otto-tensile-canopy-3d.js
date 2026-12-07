// Otto Tensile Canopy 3D - Infinite Library (Sketch 3D)
param("arch", 0.75, 0.35, 1.2);
param("ribs", 16, 10, 22);
param("spin", 0.2, 0.0, 0.8);

function canopyY(x, z, a) {
  const r2 = x * x + z * z;
  const saddle = a * (x * x - z * z) * 0.52;
  const uplift = 0.42 * exp(-r2 * 0.9);
  return 0.15 + saddle + uplift;
}

function draw(t) {
  push();
  rotateX(0.44 + 0.05 * sin(t * 0.35));
  rotateY(0.52 + t * spin * 0.3);

  // Dark basalt base plinth
  push();
  translate(0, -0.82, 0);
  fill(0.11, 0.13, 0.17);
  box(3.1, 0.09, 3.1);
  pop();

  const n = Math.floor(ribs);
  const span = 2.2;
  const half = span * 0.5;
  const step = span / n;
  const breathe = arch * (1.0 + 0.06 * sin(t * 0.8));

  // Prestressed ivory membrane patches & seam ribs
  for (let i = 0; i < n; i++) {
    const x = -half + (i + 0.5) * step;
    for (let j = 0; j < n; j++) {
      const z = -half + (j + 0.5) * step;
      const r = sqrt(x * x + z * z);
      if (r > 1.48) continue;

      const y = canopyY(x, z, breathe);
      const yx = canopyY(x + 0.04, z, breathe) - y;
      const yz = canopyY(x, z + 0.04, breathe) - y;
      const rx = atan2(-yz, 0.04);
      const rz = atan2(yx, 0.04);

      push();
      translate(x, y, z);
      rotateZ(rz);
      rotateX(rx);
      const shade = 0.94 - 0.12 * (r / 1.48);
      fill(shade * 0.96, shade * 0.93, shade * 0.88);
      box(step * 1.04, 0.025, step * 1.04);
      pop();
    }
  }

  // Primary steel compression masts at 4 corner anchor points
  const anchors = [
    [-1.12, -1.12], [1.12, -1.12], [1.12, 1.12], [-1.12, 1.12]
  ];
  for (let k = 0; k < anchors.length; k++) {
    const ax = anchors[k][0];
    const az = anchors[k][1];
    const topY = canopyY(ax, az, breathe) + 0.28;
    const hMast = topY + 0.78;
    push();
    translate(ax, -0.78 + hMast * 0.5, az);
    fill(0.29, 0.38, 0.48);
    cylinder(0.038, hMast, 12);
    pop();

    // Mast cap finial
    push();
    translate(ax, topY + 0.03, az);
    fill(0.82, 0.56, 0.24);
    sphere(0.065, 10);
    pop();
  }

  // Catenary perimeter tension cables
  for (let k = 0; k < 4; k++) {
    const p0 = anchors[k];
    const p1 = anchors[(k + 1) % 4];
    for (let s = 0; s < 12; s++) {
      const u = (s + 0.5) / 12;
      const x = p0[0] + (p1[0] - p0[0]) * u;
      const z = p0[1] + (p1[1] - p0[1]) * u;
      const y = canopyY(x, z, breathe) - 0.02;
      push();
      translate(x, y, z);
      fill(0.24, 0.28, 0.34);
      box(0.18, 0.028, 0.028);
      pop();
    }
  }

  pop();
}
