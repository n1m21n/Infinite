// Gyroid TPMS Lattice 3D - Infinite Library (Sketch 3D)
param("cells", 3, 2, 4);
param("twistAmp", 0.85, 0.3, 1.4);
param("orbit", 0.18, 0.0, 0.6);

function draw(t) {
  const nC = floor(cells);
  scale(0.55);
  rotateY(0.58 + sin(t * orbit) * 0.25);
  rotateX(0.42);

  // Obsidian display plinth
  push();
  translate(0, -1.55, 0);
  fill(0.10, 0.10, 0.14);
  box(3.4, 0.18, 3.4);
  pop();

  // Triply periodic gyroid nodal struts approximated via coupled sinusoidal saddle ribbons
  const steps = 16;
  const span = 2.5;
  for (let ix = 0; ix < nC; ix++) {
    for (let iz = 0; iz < nC; iz++) {
      const ox = (ix - (nC - 1) * 0.5) * (span / nC);
      const oz = (iz - (nC - 1) * 0.5) * (span / nC);

      for (let s = 0; s < steps; s++) {
        const u = s / max(1, steps - 1);
        const ph = u * TAU + (ix + iz) * 1.5708;
        const y = (u - 0.5) * 2.2 - 0.12;
        const dx = sin(ph) * 0.34 * twistAmp;
        const dz = cos(ph) * 0.34 * twistAmp;

        push();
        translate(ox + dx, y, oz + dz);
        rotateY(ph * 0.5);
        rotateX(sin(ph) * 0.45);
        if ((s + ix + iz) % 3 === 0) {
          fill(0.929, 0.918, 0.878); // bone ivory
        } else if ((s + ix + iz) % 3 === 1) {
          fill(0.173, 0.478, 0.294); // deep jade
        } else {
          fill(0.722, 0.478, 0.165); // warm ochre
        }
        torus(0.28, 0.072);
        pop();
      }
    }
  }
}
