// Weaire-Phelan Foam 3D - Infinite Library (Sketch 3D)
param("cells", 14, 6, 20);
param("spread", 1.15, 0.7, 1.6);
param("spin", 0.22, 0.0, 0.6);

function draw(t) {
  rotateX(0.58);
  rotateZ(t * spin + 0.42);

  // Architectural board-formed concrete base plinth
  push();
  translate(0, 0, -0.92);
  fill(0.28, 0.27, 0.25);
  box(2.8, 2.8, 0.10);
  pop();

  // Cluster of alternating polyhedral foam cells
  const offsets = [
    [0.0, 0.0, 0.15, 0.42, 0],
    [0.62, 0.18, 0.02, 0.36, 1],
    [-0.58, 0.24, 0.08, 0.37, 1],
    [0.14, 0.62, 0.04, 0.35, 0],
    [-0.18, -0.60, 0.10, 0.38, 1],
    [0.54, -0.48, -0.18, 0.33, 0],
    [-0.56, -0.44, -0.22, 0.34, 0],
    [0.08, 0.12, 0.68, 0.34, 1],
    [0.44, 0.48, 0.46, 0.30, 0],
    [-0.46, 0.44, 0.44, 0.31, 1],
    [0.36, -0.36, 0.50, 0.29, 1],
    [-0.38, -0.34, 0.48, 0.30, 0],
    [0.82, -0.14, -0.38, 0.28, 1],
    [-0.80, 0.08, -0.36, 0.28, 0]
  ];

  const nCells = min(Math.floor(cells), offsets.length);
  for (let i = 0; i < nCells; i++) {
    const o = offsets[i];
    const px = o[0] * spread;
    const py = o[1] * spread;
    const pz = o[2] * spread;
    const r = o[3];
    const kind = o[4];

    push();
    translate(px, py, pz);
    rotateY(i * 0.52 + sin(t * 0.35 + i) * 0.08);
    rotateX(i * 0.37);

    // Brushed stainless vs dark anodized slate facets
    if (kind === 0) {
      fill(0.82, 0.85, 0.89);
    } else {
      fill(0.32, 0.36, 0.41);
    }
    box(r * 1.15, r * 1.05, r * 0.95);

    rotateZ(0.785);
    rotateX(0.615);
    if (kind === 0) {
      fill(0.72, 0.76, 0.81);
    } else {
      fill(0.45, 0.49, 0.54);
    }
    box(r * 1.08, r * 0.92, r * 1.08);

    // Edge strut collar
    fill(0.18, 0.20, 0.24);
    torus(r * 0.56, 0.022);
    pop();
  }
}