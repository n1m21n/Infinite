// Physichromie Chromatic Fins 3D - Infinite Library (Sketch 3D)
param("fins", 36, 16, 60);
param("wave", 0.32, 0.05, 0.7);
param("spin", 0.35, 0.0, 1.2);

function draw(t) {
  const n = Math.floor(fins);
  const widthSpan = 2.6;
  const step = widthSpan / n;

  push();
  rotateX(0.22 + 0.10 * sin(t * 0.4));
  rotateY(0.38 * sin(t * spin));

  // Dark matte backing frame
  push();
  translate(0, 0, -0.14);
  fill(0.08, 0.09, 0.11);
  box(widthSpan + 0.24, 1.95, 0.06);
  pop();

  // Horizontal structural datum rails
  for (let r = -1; r <= 1; r++) {
    push();
    translate(0, r * 0.86, -0.06);
    fill(0.16, 0.17, 0.19);
    box(widthSpan + 0.16, 0.04, 0.08);
    pop();
  }

  // Alternating chromatic vertical louver fins
  const colors = [
    [0.851, 0.220, 0.161], // Vermilion
    [0.118, 0.357, 0.722], // Cobalt
    [0.918, 0.702, 0.031], // Cadmium Yellow
    [0.820, 0.840, 0.860], // Brushed Aluminum
  ];

  for (let i = 0; i < n; i++) {
    const u = i / (n - 1);
    const x = -widthSpan * 0.5 + i * step;
    const zOff = wave * 0.35 * sin(u * TAU * 1.5 + t * 0.9);
    const finAngle = 0.42 * cos(u * TAU * 1.5 + t * 0.6);
    const col = colors[i % 4];
    const hScale = 1.65 - 0.18 * Math.abs(sin(u * PI * 2.0 + t * 0.5));

    push();
    translate(x, 0, zOff);
    rotateY(finAngle);
    fill(col[0], col[1], col[2]);
    box(0.022, hScale, 0.22);
    pop();
  }

  pop();
}