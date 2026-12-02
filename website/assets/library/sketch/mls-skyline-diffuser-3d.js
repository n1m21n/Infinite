// MLS Skyline Diffuser 3D - Infinite Library (Sketch 3D)
param("grid", 11, 7, 13);
param("relief", 1.1, 0.4, 2.0);
param("breathe", 0.25, 0.0, 0.8);

function draw(t) {
  const n = floor(grid);
  const span = 2.6;
  const cell = span / n;

  // Brutalist dark timber backing plinth
  push();
  translate(0, -0.35, 0);
  fill(0.18, 0.11, 0.08);
  box(span + 0.34, 0.22, span + 0.34);
  pop();

  // Four perimeter brass/copper mounting rails
  for (let s = 0; s < 4; s++) {
    push();
    rotateY(s * PI * 0.5);
    translate(0, -0.18, span * 0.5 + 0.12);
    fill(0.85, 0.48, 0.21);
    box(span + 0.34, 0.16, 0.10);
    pop();
  }

  // Prime-sequence 2D skyline diffuser columns
  for (let ix = 0; ix < n; ix++) {
    for (let iz = 0; iz < n; iz++) {
      // Quadratic-residue / MLS pseudo-random prime height
      const q = ((ix * ix + iz * iz * 3 + ix * iz) % 7) / 6.0;
      const wave = 0.5 + 0.5 * sin(t * 1.1 + ix * 0.65 - iz * 0.45);
      const h = (0.28 + q * 0.95 + wave * 0.22 * breathe) * relief;
      const px = (ix - (n - 1) * 0.5) * cell;
      const pz = (iz - (n - 1) * 0.5) * cell;

      push();
      translate(px, h * 0.5 - 0.24, pz);
      // Warm mahogany to amber-copper gradient by column height
      const rCol = 0.36 + 0.52 * q;
      const gCol = 0.18 + 0.34 * q;
      const bCol = 0.11 + 0.12 * q;
      fill(rCol, gCol, bCol);
      box(cell * 0.86, h, cell * 0.86);

      // Specular copper cap on tall wells
      if (q > 0.65) {
        translate(0, h * 0.5 + 0.015, 0);
        fill(0.95, 0.78, 0.55);
        box(cell * 0.82, 0.03, cell * 0.82);
      }
      pop();
    }
  }
}
