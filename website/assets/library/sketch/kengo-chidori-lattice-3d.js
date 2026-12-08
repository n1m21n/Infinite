// Kengo Chidori Lattice 3D - Infinite Library (Sketch 3D)
param("grid", 4, 3, 6);
param("pitch", 0.42, 0.28, 0.62);
param("spin", 0.22, 0.0, 0.8);

function draw(t) {
  push();
  rotateX(0.36 + 0.05 * sin(t * 0.4));
  rotateY(0.52 + t * spin * 0.35);

  const n = Math.floor(grid);
  const half = (n - 1) * 0.5;
  const span = n * pitch;
  const thick = pitch * 0.14;

  // Dark charred cedar (yakisugi) plinth
  push();
  translate(0, -half * pitch - pitch * 0.75, 0);
  fill(0.11, 0.09, 0.08);
  box(span * 1.18, 0.09, span * 1.18);
  pop();

  // Interlocking X, Y, Z hinoki cypress Chidori timber members
  for (let iy = 0; iy < n; iy++) {
    const y = (iy - half) * pitch;
    for (let iz = 0; iz < n; iz++) {
      const z = (iz - half) * pitch;
      // Skip outer corners for stepped Kengo silhouette
      if (iy === n - 1 && (iz === 0 || iz === n - 1)) continue;
      push();
      translate(0, y, z);
      fill(0.84, 0.69, 0.48);
      box(span * 0.96, thick, thick);
      pop();
    }
  }

  for (let ix = 0; ix < n; ix++) {
    const x = (ix - half) * pitch;
    for (let iz = 0; iz < n; iz++) {
      const z = (iz - half) * pitch;
      if (ix === n - 1 && iz === n - 1) continue;
      push();
      translate(x, 0, z);
      fill(0.72, 0.54, 0.34);
      box(thick, span * 0.96, thick);
      pop();
    }
  }

  for (let ix = 0; ix < n; ix++) {
    const x = (ix - half) * pitch;
    for (let iy = 0; iy < n; iy++) {
      const y = (iy - half) * pitch;
      if (iy === n - 1 && ix === 0) continue;
      push();
      translate(x, y, 0);
      fill(0.92, 0.82, 0.66);
      box(thick, thick, span * 0.96);
      pop();
    }
  }

  // Brass joinery dowel pins at interior intersections
  for (let ix = 0; ix < n; ix++) {
    for (let iy = 0; iy < n; iy++) {
      for (let iz = 0; iz < n; iz++) {
        if ((ix + iy + iz) % 2 !== 0) continue;
        push();
        translate((ix - half) * pitch, (iy - half) * pitch, (iz - half) * pitch);
        fill(0.78, 0.58, 0.24);
        sphere(thick * 0.68, 8);
        pop();
      }
    }
  }

  pop();
}
