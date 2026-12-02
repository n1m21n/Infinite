// Noguchi Akari Ribs 3D - Infinite Library (Sketch 3D)
param("ribs", 26, 14, 38);
param("domeH", 1.25, 0.8, 1.7);
param("orbit", 0.2, 0.0, 0.6);

function draw(t) {
  scale(0.66);
  rotateY(0.4 + sin(t * orbit) * 0.35);
  rotateX(0.22);

  // Gallery plinth disc (#D8D3C8)
  push();
  translate(0, -1.25, 0);
  fill(0.847, 0.827, 0.784);
  cylinder(1.55, 0.08);
  pop();

  // Three slender blackened-steel tripod legs (#1E2022)
  fill(0.118, 0.125, 0.133);
  for (let k = 0; k < 3; k++) {
    const a = (k / 3) * TAU + 0.35;
    push();
    rotateY(a);
    translate(0.72, -0.58, 0);
    rotateZ(-0.24);
    cylinder(0.022, 1.38);
    pop();
  }

  // Stacked horizontal bamboo-ribbed washi paper dome
  const nR = floor(ribs);
  for (let i = 0; i < nR; i++) {
    const u = i / max(1, nR - 1);
    const phi = u * (PI * 0.52);
    const rad = 1.28 * cos(phi * 0.88) + 0.14;
    const y = -0.10 + sin(phi) * domeH;
    push();
    translate(0, y, 0);
    // Warm backlit washi ivory alternating with subtle bamboo rib shadow
    if (i % 2 === 0) {
      fill(0.949, 0.902, 0.816);
    } else {
      fill(0.886, 0.824, 0.710);
    }
    torus(rad, 0.042);
    pop();
  }

  // Inner warm incandescent glow core
  push();
  translate(0, 0.48, 0);
  fill(0.98, 0.84, 0.58);
  sphere(0.42);
  pop();

  // Cedar-amber top collar (#C26A28)
  push();
  translate(0, -0.10 + domeH + 0.06, 0);
  fill(0.761, 0.416, 0.157);
  cylinder(0.28, 0.11);
  pop();

  // Wire bail handle
  fill(0.14, 0.14, 0.15);
  for (let s = -1; s <= 1; s += 2) {
    push();
    translate(s * 0.22, -0.10 + domeH + 0.28, 0);
    cylinder(0.014, 0.38);
    pop();
  }
  push();
  translate(0, -0.10 + domeH + 0.47, 0);
  rotateZ(PI * 0.5);
  fill(0.761, 0.416, 0.157);
  cylinder(0.025, 0.46);
  pop();
}