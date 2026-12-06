// Brutalist Waffle Slab 3D - Infinite Library (Sketch 3D)
param("grid", 7, 4, 11);
param("depth", 0.28, 0.12, 0.48);
param("drift", 0.16, 0.0, 0.5);

function draw(t) {
  const n = Math.floor(grid);
  const span = 2.5;
  const step = span / n;

  push();
  // Tilt downward toward camera so the coffered waffle grid and piers are framed cleanly
  rotateX(0.68 + 0.08 * sin(t * drift));
  rotateY(0.55 + t * drift * 0.35);

  // Two-way intersecting concrete waffle ribs (open-sky brutalist lattice)
  for (let i = 0; i <= n; i++) {
    const pos = -span * 0.5 + i * step;
    const shade = 0.62 + 0.12 * sin(i * 0.9);
    // X-direction rib
    push();
    translate(0, 0.25, pos);
    fill(shade, shade * 0.98, shade * 0.95);
    box(span + 0.14, depth, 0.065);
    pop();
    // Z-direction rib
    push();
    translate(pos, 0.25, 0);
    fill(shade * 0.88, shade * 0.87, shade * 0.85);
    box(0.065, depth, span + 0.14);
    pop();
  }

  // Stepped warm acoustic coffer inserts inside alternating bays
  for (let i = 0; i < n; i++) {
    for (let j = 0; j < n; j++) {
      const cx = -span * 0.5 + (i + 0.5) * step;
      const cz = -span * 0.5 + (j + 0.5) * step;
      const wave = 0.05 * sin(i * 0.8 + j * 0.8 + t * 0.9);
      const isWarm = ((i + j) % 2 === 0);
      push();
      translate(cx, 0.22 + wave, cz);
      if (isWarm) {
        fill(0.86, 0.72, 0.54);
      } else {
        fill(0.24, 0.27, 0.31);
      }
      box(step * 0.62, 0.055, step * 0.62);
      pop();
    }
  }

  // Four octagonal concrete drop-cap piers
  const pierOff = span * 0.34;
  const piers = [
    [-pierOff, -pierOff],
    [pierOff, -pierOff],
    [-pierOff, pierOff],
    [pierOff, pierOff],
  ];
  for (let p = 0; p < piers.length; p++) {
    const px = piers[p][0];
    const pz = piers[p][1];
    push();
    translate(px, 0.04, pz);
    fill(0.70, 0.69, 0.67);
    box(0.38, 0.10, 0.38);
    pop();
    push();
    translate(px, -0.45, pz);
    fill(0.48, 0.50, 0.53);
    cylinder(0.11, 0.92, 8);
    pop();
  }

  // Base plinth floor
  push();
  translate(0, -0.92, 0);
  fill(0.18, 0.20, 0.23);
  box(span + 0.28, 0.06, span + 0.28);
  pop();

  pop();
}