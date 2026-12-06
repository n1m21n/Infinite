// Miura-Ori Folded Vault 3D - Infinite Library (Sketch 3D)
param("cols", 8, 6, 12);
param("rows", 8, 6, 12);
param("fold", 0.52, 0.25, 0.85);

function draw(t) {
  rotateX(0.64);
  rotateZ(t * 0.16 + 0.55);

  // Dark basalt plinth base
  push();
  translate(0, 0, -0.74);
  fill(0.11, 0.12, 0.14);
  box(2.15, 1.95, 0.08);
  pop();

  const nx = Math.floor(cols);
  const ny = Math.floor(rows);
  const foldAnim = fold + 0.10 * Math.sin(t * 0.7);
  const cellW = 1.78 / nx;
  const cellH = 1.62 / ny;

  for (let ix = 0; ix < nx; ix++) {
    const ux = (ix + 0.5) / nx - 0.5;
    for (let iy = 0; iy < ny; iy++) {
      const uy = (iy + 0.5) / ny - 0.5;
      const archZ = 0.42 * Math.cos(ux * Math.PI * 0.95) - 0.15;
      const zig = ((ix + iy) % 2 === 0) ? 1.0 : -1.0;
      const ridgeZ = archZ + zig * 0.075 * foldAnim;

      const px = ux * 1.78 + ((iy % 2 === 0) ? 0.03 : -0.03);
      const py = uy * 1.62;

      push();
      translate(px, py, ridgeZ);
      rotateX(zig * foldAnim * 0.58);
      rotateY(ux * -0.45 + zig * 0.22);
      if ((ix + iy) % 2 === 0) {
        fill(0.72, 0.53, 0.30); // Warm anodized bronze facet
      } else {
        fill(0.84, 0.86, 0.89); // Brushed aluminum facet
      }
      box(cellW * 0.94, cellH * 0.94, 0.022);
      pop();

      // Articulated brass hinge pin at alternate ridge nodes
      if ((ix + iy) % 2 === 0) {
        push();
        translate(px, py, ridgeZ + 0.025);
        fill(0.86, 0.70, 0.38);
        sphere(0.020);
        pop();
      }
    }
  }
}
