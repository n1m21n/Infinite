// Zumthor Vals Quartzite 3D - Infinite Library (Sketch 3D)
param("strata", 7, 4, 12);
param("spin", 0.14, 0.0, 0.5);
param("pitch", 0.48, 0.2, 0.85);

function draw(t) {
  rotateX(pitch);
  rotateZ(t * spin + 0.62);

  // Calm dark thermal water basin
  push();
  translate(0, 0, -0.68);
  fill(0.11, 0.21, 0.25);
  box(2.35, 2.35, 0.06);
  pop();

  // Submerged quartzite stepping plinth
  push();
  translate(-0.25, 0.15, -0.60);
  fill(0.28, 0.33, 0.35);
  box(1.15, 0.85, 0.10);
  pop();

  const layers = Math.floor(strata);
  const blocks = [
    [-0.65, -0.55, 0.56, 0.48, 1.18],
    [ 0.62, -0.52, 0.52, 0.58, 1.24],
    [-0.58,  0.58, 0.64, 0.46, 1.12],
    [ 0.58,  0.60, 0.48, 0.52, 1.28],
    [ 0.02, -0.05, 0.34, 0.34, 0.96]
  ];

  // Stacked Valser quartzite strata piers
  for (let b = 0; b < blocks.length; b++) {
    const bx = blocks[b][0];
    const by = blocks[b][1];
    const bw = blocks[b][2];
    const bd = blocks[b][3];
    const bh = blocks[b][4];
    const sh = bh / layers;

    for (let s = 0; s < layers; s++) {
      const z = -0.64 + (s + 0.5) * sh;
      const shade = 0.34 + 0.04 * ((s + b) % 3) + 0.02 * sin(s * 1.7);
      push();
      translate(bx, by, z);
      fill(shade, shade + 0.02, shade + 0.03);
      box(bw, bd, sh * 0.92);
      pop();
    }
  }

  // Cantilevered roof slabs separated by narrow clerestory light slits
  const roofs = [
    [-0.58, 0.0, 0.96, 1.88, 0.11, 0.62],
    [ 0.56, 0.0, 0.92, 1.88, 0.11, 0.64]
  ];
  for (let r = 0; r < roofs.length; r++) {
    push();
    translate(roofs[r][0], roofs[r][1], roofs[r][5]);
    fill(0.56, 0.60, 0.62);
    box(roofs[r][2], roofs[r][3], roofs[r][4]);
    pop();
  }

  // Warm bronze thermal lamp accent inside central chamber
  push();
  translate(0.02, -0.05, 0.38);
  fill(0.88, 0.68, 0.38);
  box(0.14, 0.14, 0.05);
  pop();
}