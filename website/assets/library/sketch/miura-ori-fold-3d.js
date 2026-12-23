// Miura-Ori Fold 3D - Infinite Library (Sketch 3D)
param("cols", 8, 4, 14);
param("rows", 6, 4, 10);
param("fold", 0.58, 0.2, 0.9);

function draw(t) {
  const nc = floor(cols);
  const nr = floor(rows);
  const compress = fold + 0.10 * sin(t * 0.8);
  const dx = 0.42 * (1.0 - 0.35 * compress);
  const dz = 0.44 * (1.0 - 0.25 * compress);
  const ridgeH = 0.36 * compress;
  const zig = 0.16;

  // Obsidian display plinth underneath
  push();
  translate(0, -0.55, 0);
  fill(0.11, 0.12, 0.13);
  box(nc * dx + 1.2, 0.16, nr * dz + 1.2);
  pop();

  // Tilted architectural display angle
  push();
  rotateX(0.32);
  rotateY(0.28 + t * 0.14);

  const ox = -(nc - 1) * dx * 0.5;
  const oz = -(nr - 1) * dz * 0.5;

  for (let r = 0; r < nr; r++) {
    for (let c = 0; c < nc; c++) {
      const parity = (r % 2 === 0) ? 1 : -1;
      const x = ox + c * dx + parity * zig * 0.5;
      const z = oz + r * dz;
      const y = (c % 2 === 0 ? 1 : -1) * ridgeH * 0.5;
      const tiltZ = (c % 2 === 0 ? 1 : -1) * compress * 0.65;
      const tiltX = parity * compress * 0.28;

      push();
      translate(x, y, z);
      rotateZ(tiltZ);
      rotateX(tiltX);
      // Warm alabaster & limestone facet contrast
      const shade = 0.78 + 0.14 * ((c + r) % 2);
      fill(shade, shade * 0.98, shade * 0.94);
      box(dx * 1.06, 0.032, dz * 1.08);
      pop();
    }
  }
  pop();
}
