// Dieste Gaussian Vault 3D - Infinite Library (Sketch 3D)
param("waves", 5, 3, 8);
param("arch", 1.05, 0.6, 1.5);
param("ripple", 0.22, 0.0, 0.8);

function draw(t) {
  const nRibs = 16;
  const nSeg = 11;
  const spanX = 2.8;
  const spanZ = 2.5;

  // Warm limestone floor slab
  push();
  translate(0, -0.78, 0);
  fill(0.91, 0.87, 0.80);
  box(3.3, 0.14, 3.0);
  pop();

  // Twin side colonnade piers
  for (let side = -1; side <= 1; side += 2) {
    for (let k = 0; k < 5; k++) {
      const pz = (k - 2) * 0.58;
      push();
      translate(side * 1.32, -0.22, pz);
      fill(0.24, 0.19, 0.17);
      box(0.18, 1.02, 0.18);
      pop();
    }
  }

  // Undulating Gaussian brick shell ribs
  for (let iz = 0; iz < nRibs; iz++) {
    const u = iz / (nRibs - 1);
    const pz = (u - 0.5) * spanZ;
    const waveH = 0.26 * sin(u * PI * waves + t * 0.9 * ripple);

    for (let ix = 0; ix < nSeg; ix++) {
      const v = (ix / (nSeg - 1)) * 2.0 - 1.0; // -1..1 across arch
      const px = v * (spanX * 0.5);
      const py = (0.85 - 0.92 * v * v) * arch + waveH * (1.0 - v * v * 0.6);
      const tilt = atan2(-1.84 * v * arch, spanX * 0.5);

      push();
      translate(px, py, pz);
      rotateZ(tilt);
      // Alternating terracotta brick & mortar-toned ribs
      const shade = 0.65 + 0.25 * (1.0 - abs(v));
      if (iz % 2 === 0) {
        fill(0.72 * shade, 0.32 * shade, 0.21 * shade);
      } else {
        fill(0.54 * shade, 0.24 * shade, 0.16 * shade);
      }
      box(0.29, 0.11, spanZ / nRibs * 0.92);
      pop();
    }
  }
}