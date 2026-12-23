// Cruz-Diez Louver 3D - Infinite Library (Sketch 3D)
param("fins", 36, 18, 64);
param("arc", 2.2, 1.0, 3.1);
param("sweep", 0.35, 0.0, 1.0);

function draw(t) {
  const n = floor(fins);
  const radius = 1.65;

  // Concrete terrazzo base ring
  push();
  translate(0, -0.82, 0);
  fill(0.26, 0.27, 0.29);
  cylinder(radius + 0.35, 0.14);
  pop();

  push();
  rotateY(sin(t * 0.45) * 0.35 * sweep - 0.3);
  rotateX(0.18);

  for (let i = 0; i < n; i++) {
    const u = i / max(1, n - 1);
    const a = (u - 0.5) * arc;
    const x = sin(a) * radius;
    const z = cos(a) * radius - radius * 0.45;
    const wave = sin(u * 6.28318 * 2.0 + t * 1.1) * 0.18;

    push();
    translate(x, 0, z);
    rotateY(-a + wave * 0.45);

    // Alternating Physichromie chromatic fins: vermilion, copper, brushed silver
    const band = i % 3;
    if (band === 0) {
      fill(0.83, 0.32, 0.16);
    } else if (band === 1) {
      fill(0.77, 0.54, 0.35);
    } else {
      fill(0.78, 0.81, 0.85);
    }
    box(0.045, 1.45 + 0.15 * sin(u * 3.14159), 0.24);
    pop();
  }
  pop();
}
