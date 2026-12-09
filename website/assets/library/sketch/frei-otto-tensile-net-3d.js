// Frei Otto Tensile Net 3D - Infinite Library (Sketch 3D)
param("grid", 14, 10, 18);
param("saddle", 0.52, 0.25, 0.85);
param("mastH", 1.35, 0.9, 1.7);

function draw(t) {
  const yaw = 0.52 + sin(t * 0.20) * 0.16;
  rotateY(yaw);
  rotateX(0.28);

  // Dark charcoal architectural site base
  push();
  translate(0, -0.95, 0);
  fill(0.14, 0.15, 0.17);
  box(3.9, 0.12, 3.9);
  pop();

  // 4 inclined steel compression masts at alternating high/low saddle corners
  const corners = [
    [-1.45,  1.0, -1.45,  0.18,  0.18],
    [ 1.45,  1.0,  1.45, -0.18, -0.18],
    [-1.45, -0.25,  1.45,  0.15, -0.15],
    [ 1.45, -0.25, -1.45, -0.15,  0.15]
  ];
  for (let i = 0; i < 4; i++) {
    const c = corners[i];
    const topY = -0.88 + mastH * (c[1] > 0 ? 1.0 : 0.45);
    push();
    translate(c[0] * 0.88, (-0.88 + topY) * 0.5, c[2] * 0.88);
    rotateZ(c[3]);
    rotateX(c[4]);
    fill(0.28, 0.30, 0.33);
    cylinder(0.038, abs(topY + 0.88));
    pop();

    // Anchor tie-back foot
    push();
    translate(c[0], -0.86, c[2]);
    fill(0.76, 0.45, 0.26);
    box(0.14, 0.10, 0.14);
    pop();
  }

  // Anticlastic hyperbolic-paraboloid cable-net membrane: y = saddle * (u*v)
  const n = floor(grid);
  const span = 1.32;
  for (let ix = 0; ix < n; ix++) {
    const u = (ix / (n - 1)) * 2.0 - 1.0;
    for (let iz = 0; iz < n; iz++) {
      const v = (iz / (n - 1)) * 2.0 - 1.0;
      const x = u * span;
      const z = v * span;
      const y = 0.08 + saddle * (u * u - v * v) * 0.85;

      // Membrane node / PTFE canopy cell
      push();
      translate(x, y, z);
      const tiltX = -saddle * v * 0.9;
      const tiltZ = saddle * u * 0.9;
      rotateX(tiltX);
      rotateZ(tiltZ);
      const light = 0.72 + 0.22 * (u * u - v * v);
      fill(light * 0.96, light * 0.94, light * 0.88);
      box(span * 1.75 / n, 0.025, span * 1.75 / n);
      pop();

      // Tensioned steel cable ribs along U and V
      if (ix % 2 === 0) {
        push();
        translate(x, y + 0.015, z);
        rotateX(-saddle * v * 0.9);
        fill(0.24, 0.26, 0.29);
        box(0.018, 0.018, span * 2.1 / n);
        pop();
      }
      if (iz % 2 === 0) {
        push();
        translate(x, y + 0.015, z);
        rotateZ(saddle * u * 0.9);
        fill(0.24, 0.26, 0.29);
        box(span * 2.1 / n, 0.018, 0.018);
        pop();
      }
    }
  }
}
