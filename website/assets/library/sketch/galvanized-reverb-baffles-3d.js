// Galvanized Reverb Baffles 3D - Infinite Library (Sketch 3D)
param("vanes", 7, 4, 10);
param("spin", 0.35, 0.0, 1.2);
param("tilt", 0.55, 0.1, 1.0);

function draw(t) {
  // Galvanized steel chamber floor slab
  push();
  translate(0, -1.25, 0);
  fill(0.42, 0.49, 0.54);
  box(3.4, 0.10, 3.4);
  pop();

  // Back & side galvanized acoustic wall panels
  push();
  translate(0, 0.15, -1.65);
  fill(0.24, 0.34, 0.40);
  box(3.4, 2.8, 0.08);
  pop();

  push();
  translate(-1.65, 0.15, 0);
  fill(0.32, 0.40, 0.46);
  box(0.08, 2.8, 3.4);
  pop();

  // Central rotating diffuser mast
  push();
  translate(-0.15, 0.1, -0.15);
  fill(0.18, 0.42, 0.66);
  cylinder(0.055, 2.65);

  const count = floor(vanes);
  for (let i = 0; i < count; i++) {
    const y = -0.95 + (i / max(1, count - 1)) * 1.9;
    const yaw = t * spin + i * 1.15;
    const pitch = (i % 2 === 0 ? 1 : -1) * 0.42 * tilt;
    push();
    translate(0, y, 0);
    rotateY(yaw);
    rotateX(pitch);
    translate(0.32, 0, 0);
    fill(0.77, 0.82, 0.85);
    box(0.88, 0.025, 0.56);
    pop();
  }
  pop();

  // Rust-orange acoustic measurement tripod on right flank
  const tx = 1.05;
  const tz = 0.72;
  for (let k = 0; k < 3; k++) {
    const a = (k * TAU) / 3 + 0.3;
    push();
    translate(tx + cos(a) * 0.18, -0.72, tz + sin(a) * 0.18);
    rotateY(-a);
    rotateZ(0.32);
    fill(0.79, 0.29, 0.16);
    cylinder(0.025, 1.05);
    pop();
  }
  // Log-periodic antenna / measurement array head
  push();
  translate(tx, -0.15, tz);
  rotateY(-0.65);
  fill(0.86, 0.89, 0.91);
  box(0.55, 0.03, 0.03);
  for (let d = 0; d < 6; d++) {
    push();
    translate(-0.2 + d * 0.08, 0, 0);
    fill(0.88, 0.90, 0.92);
    box(0.02, 0.14 + (5 - d) * 0.07, 0.02);
    pop();
  }
  pop();
}
