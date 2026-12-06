// Frei Otto Tensile Mast 3D - Infinite Library (Sketch 3D)
param("grid", 9, 5, 13);
param("spin", 0.18, 0.0, 0.6);
param("pitch", 0.62, 0.25, 0.95);

function draw(t) {
  rotateX(pitch);
  rotateZ(t * spin + 0.55);

  // Dark slate site plinth
  push();
  translate(0, 0, -0.78);
  fill(0.14, 0.17, 0.20);
  box(2.7, 2.7, 0.08);
  pop();

  // Four concrete anchor abutments at corners
  const anchors = [[-1.05, -1.05], [1.05, -1.05], [-1.05, 1.05], [1.05, 1.05]];
  for (let i = 0; i < anchors.length; i++) {
    push();
    translate(anchors[i][0], anchors[i][1], -0.66);
    fill(0.55, 0.58, 0.60);
    box(0.22, 0.22, 0.18);
    pop();
  }

  // Twin tilted tubular steel masts
  const mastPos = [[-0.58, 0.0], [0.58, 0.0]];
  for (let m = 0; m < 2; m++) {
    push();
    translate(mastPos[m][0], mastPos[m][1], 0.08);
    rotateY(m === 0 ? -0.18 : 0.18);
    fill(0.76, 0.80, 0.84);
    cylinder(0.042, 1.65);
    // Cast steel crown collar
    translate(0, 0, 0.82);
    fill(0.28, 0.32, 0.36);
    sphere(0.075);
    pop();
  }

  // Hyperbolic paraboloid cable-net membrane: z = 0.28 * (x^2 - y^2) + 0.12
  const n = Math.floor(grid);
  const span = 1.85;
  const step = span / (n - 1);

  for (let i = 0; i < n; i++) {
    const x = -span * 0.5 + i * step;
    for (let j = 0; j < n; j++) {
      const y = -span * 0.5 + j * step;
      const z = 0.26 * (x * x - y * y) + 0.10;

      // Cast steel clamp node & translucent acrylic panel dot
      push();
      translate(x, y, z);
      fill(0.72, 0.84, 0.94);
      sphere(0.028);
      pop();

      // X-direction cable rib
      if (i < n - 1) {
        const nx = x + step;
        const nz = 0.26 * (nx * nx - y * y) + 0.10;
        const mx = (x + nx) * 0.5;
        const mz = (z + nz) * 0.5;
        const dx = nx - x;
        const dz = nz - z;
        const segLen = Math.sqrt(dx * dx + dz * dz);
        const tiltY = Math.atan2(dz, dx);
        push();
        translate(mx, y, mz);
        rotateY(-tiltY);
        fill(0.22, 0.26, 0.30);
        box(segLen, 0.014, 0.014);
        pop();
      }

      // Y-direction cable rib
      if (j < n - 1) {
        const ny = y + step;
        const nz = 0.26 * (x * x - ny * ny) + 0.10;
        const my = (y + ny) * 0.5;
        const mz = (z + nz) * 0.5;
        const dy = ny - y;
        const dz = nz - z;
        const segLen = Math.sqrt(dy * dy + dz * dz);
        const tiltX = Math.atan2(dz, dy);
        push();
        translate(x, my, mz);
        rotateX(tiltX);
        fill(0.45, 0.54, 0.62);
        box(0.014, segLen, 0.014);
        pop();
      }
    }
  }
}