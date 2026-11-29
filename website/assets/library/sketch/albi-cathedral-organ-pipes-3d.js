// Albi Cathedral Organ Pipes 3D - Infinite Library (Sketch 3D)
param("pipe_ranks", 21, 13, 29);
param("tower_lift", 0.35, 0.1, 0.65);
param("orbit_spd", 0.18, 0.0, 0.6);

function draw(t) {
  push();
  rotateY(0.24 * sin(t * orbit_spd));
  rotateX(0.12);

  push();
  translate(0, -1.05, 0);
  fill(0.416, 0.294, 0.200);
  box(3.3, 0.42, 0.85);
  pop();

  push();
  translate(0, -0.80, 0.05);
  fill(0.24, 0.18, 0.14);
  box(3.45, 0.10, 0.95);
  pop();

  const n = floor(pipe_ranks);
  const span = 2.9;
  for (let i = 0; i < n; i++) {
    const u = (i / max(1, n - 1)) * 2.0 - 1.0;
    const x = u * (span * 0.5);

    const centerTower = exp(-u * u * 16.0);
    const midTowers = exp(-pow(abs(u) - 0.52, 2) * 28.0);
    const outerTowers = exp(-pow(abs(u) - 0.95, 2) * 32.0);
    const h = 0.72 + (1.25 * centerTower + 0.85 * midTowers + 0.95 * outerTowers) * (0.75 + tower_lift);
    const rad = 0.042 + 0.024 * (centerTower + outerTowers * 0.6);
    const zOff = 0.14 * centerTower + 0.08 * outerTowers;

    push();
    translate(x, -0.68 + h * 0.5, zOff);
    fill(0.659, 0.686, 0.710);
    cylinder(rad, h);
    pop();

    push();
    translate(x, -0.68, zOff);
    fill(0.784, 0.631, 0.353);
    cylinder(rad * 1.18, 0.09);
    pop();
  }

  for (let s = -1; s <= 1; s += 2) {
    push();
    translate(s * 1.56, 0.12, 0.02);
    fill(0.416, 0.294, 0.200);
    box(0.22, 1.95, 0.72);
    pop();
  }

  push();
  translate(0, 0.15, -0.45);
  fill(0.204, 0.337, 0.545);
  box(3.1, 2.15, 0.08);
  pop();

  pop();
}
