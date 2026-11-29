// Nautilus Septa Chambers 3D - Infinite Library (Sketch 3D)
param("chambers", 32, 18, 40);
param("growth", 0.145, 0.10, 0.19);
param("spin", 0.22, 0.0, 0.8);

function draw(t) {
  push();
  rotateY(0.32 * sin(t * spin) + 0.35);
  rotateX(0.28 + 0.12 * cos(t * spin * 0.7));

  push();
  translate(0, -1.55, 0);
  fill(0.14, 0.13, 0.15);
  cylinder(2.1, 0.12);
  pop();

  const n = floor(chambers);
  const b = growth;

  for (let i = 0; i < n; i++) {
    const theta = i * 0.36;
    const r = 0.23 * exp(b * theta);
    const w = 0.17 * exp(b * theta);
    const x = r * cos(theta);
    const y = r * sin(theta);

    push();
    translate(x, y, 0);
    rotateZ(theta + 1.5708);
    fill(0.76, 0.52, 0.30);
    box(w * 0.95, w * 0.22, w * 1.15);
    pop();

    const rInner = r * 0.62;
    const sx = (r + rInner) * 0.5 * cos(theta);
    const sy = (r + rInner) * 0.5 * sin(theta);
    push();
    translate(sx, sy, 0);
    rotateZ(theta + 0.28);
    fill(0.94, 0.95, 0.98);
    box((r - rInner) * 1.05, w * 0.12, w * 0.88);
    pop();

    push();
    translate(r * 0.78 * cos(theta), r * 0.78 * sin(theta), 0);
    rotateX(1.5708);
    fill(0.788, 0.647, 0.486);
    cylinder(w * 0.11, w * 0.45);
    pop();
  }

  push();
  fill(0.92, 0.93, 0.96);
  sphere(0.11);
  pop();

  pop();
}
