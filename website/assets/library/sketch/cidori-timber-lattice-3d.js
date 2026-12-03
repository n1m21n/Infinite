// Cidori Timber Lattice 3D - Infinite Library (Sketch 3D)
param("bays", 4, 2, 6);
param("spin", 0.18, 0.0, 0.6);
param("pitch", 0.55, 0.25, 0.9);

function draw(t) {
  rotateX(pitch);
  rotateZ(t * spin + 0.55);

  const n = Math.floor(bays);
  const step = 0.42;
  const span = (n - 1) * step;
  const barLen = span + 0.52;
  const thk = 0.048;

  // Dark basalt architectural plinth
  push();
  translate(0, 0, -0.82);
  fill(0.14, 0.15, 0.17);
  box(barLen + 0.45, barLen + 0.45, 0.10);
  pop();

  // Stepped Cidori interlocking timber lattice
  for (let iz = 0; iz < n; iz++) {
    const z = (iz - (n - 1) * 0.5) * step;
    const trim = iz === n - 1 ? 0.82 : 1.0;

    for (let iy = 0; iy < n; iy++) {
      const y = (iy - (n - 1) * 0.5) * step;
      // X-axis hinoki cypress sticks
      push();
      translate(0, y, z);
      fill(0.76, 0.59, 0.39);
      box(barLen * trim, thk, thk);
      pop();
    }

    for (let ix = 0; ix < n; ix++) {
      const x = (ix - (n - 1) * 0.5) * step;
      // Y-axis golden cypress sticks
      push();
      translate(x, 0, z + thk * 0.85);
      fill(0.68, 0.51, 0.33);
      box(thk, barLen * trim, thk);
      pop();

      // Z-axis vertical posts with charred yakisugi joints on outer frame
      for (let iy = 0; iy < n; iy++) {
        if ((ix + iy + iz) % 2 === 0) {
          const y = (iy - (n - 1) * 0.5) * step;
          const isEdge = ix === 0 || ix === n - 1 || iy === 0 || iy === n - 1;
          push();
          translate(x, y, z);
          fill(isEdge ? 0.22 : 0.82, isEdge ? 0.18 : 0.66, isEdge ? 0.15 : 0.45);
          box(thk * 1.15, thk * 1.15, step + 0.18);
          pop();
        }
      }
    }
  }
}