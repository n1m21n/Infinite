// Kahn Dhaka Cylinders 3D - Infinite Library (Sketch 3D)
param("rings", 7, 4, 10);
param("tower_scale", 1.0, 0.75, 1.25);
param("orbit", 0.18, 0.0, 0.5);

function draw(t) {
  push();
  rotateY(0.28 + 0.15 * sin(t * orbit));
  rotateX(0.14);

  // Nocturnal water plinth (#191C21)
  push();
  translate(0, -1.06, 0);
  fill(0.11, 0.14, 0.18);
  box(4.0, 0.06, 3.4);
  pop();

  // Terracotta brick podium (#7A3B2E)
  push();
  translate(0, -0.92, 0.05);
  fill(0.478, 0.231, 0.180);
  box(2.8, 0.22, 2.2);
  pop();

  const nRings = floor(rings);
  // Central + flanking monumental cylindrical towers
  const towers = [
    { x: 0.0,   z: 0.22,  r: 0.46, h: 1.85 },
    { x: -0.78, z: -0.18, r: 0.36, h: 1.52 },
    { x: 0.78,  z: -0.18, r: 0.36, h: 1.52 },
    { x: -1.18, z: -0.68, r: 0.28, h: 1.28 },
    { x: 1.18,  z: -0.68, r: 0.28, h: 1.28 }
  ];

  for (let ti = 0; ti < towers.length; ti++) {
    const tw = towers[ti];
    const th = tw.h * tower_scale;
    const baseY = -0.81 + th * 0.5;

    // Concrete cylinder core (#8A7F6E)
    push();
    translate(tw.x, baseY, tw.z);
    fill(0.541, 0.498, 0.431);
    cylinder(tw.r, th, 24);
    pop();

    // Pale marble horizontal inlay bands (#E3DEC9)
    for (let r = 0; r < nRings; r++) {
      const ry = -0.72 + (r / max(1, nRings - 1)) * (th - 0.18);
      push();
      translate(tw.x, ry, tw.z);
      fill(0.890, 0.871, 0.788);
      cylinder(tw.r + 0.012, 0.032, 24);
      pop();
    }

    // Warm recessed light crown
    push();
    translate(tw.x, -0.81 + th + 0.02, tw.z);
    fill(0.88, 0.76, 0.52);
    cylinder(tw.r * 0.82, 0.03, 20);
    pop();
  }

  // Rear assembly wall with geometric light slit
  push();
  translate(0, -0.05, -0.82);
  fill(0.45, 0.41, 0.36);
  box(2.5, 1.55, 0.24);
  pop();

  pop();
}
