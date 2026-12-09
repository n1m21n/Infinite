// Toyo Ito Tube Lattice 3D - Infinite Library (Sketch 3D)
param("floors", 5, 3, 7);
param("tubes", 6, 4, 8);
param("twist", 0.42, 0.1, 0.9);

function draw(t) {
  rotateY(0.45 + t * 0.15);
  rotateX(0.22);

  const totalH = 1.85;
  const plateW = 2.05;
  const plateD = 1.55;

  // Thin cantilevered steel honeycomb floor plates
  for (let f = 0; f < floors; f++) {
    const y = -totalH * 0.5 + (f / (floors - 1)) * totalH;
    push();
    translate(0, y, 0);
    fill(0.78, 0.82, 0.85);
    box(plateW, 0.045, plateD);

    // Subtle glass curtain-wall perimeter mullions
    fill(0.32, 0.40, 0.45);
    box(plateW + 0.02, 0.02, 0.02);
    pop();
  }

  // Sculptural tubular lattice columns piercing the slabs
  const colPositions = [
    [-0.68, -0.40], [0.04, -0.44], [0.70, -0.34],
    [-0.62, 0.38],  [0.14, 0.42],  [0.68, 0.36]
  ];

  for (let c = 0; c < tubes && c < 6; c++) {
    const cx = colPositions[c][0];
    const cz = colPositions[c][1];
    const rad = (c % 2 === 0) ? 0.24 : 0.17;
    const nStruts = 8;
    const segs = 10;

    for (let s = 0; s < nStruts; s++) {
      const dir = (s % 2 === 0) ? 1.0 : -1.0;
      const baseA = (s / nStruts) * TAU;

      for (let k = 0; k < segs; k++) {
        const u = (k + 0.5) / segs;
        const y = -totalH * 0.5 + u * totalH;
        const ang = baseA + dir * u * twist * 3.14;
        const px = cx + cos(ang) * rad;
        const pz = cz + sin(ang) * rad;

        push();
        translate(px, y, pz);
        rotateY(-ang);
        rotateX(dir * 0.28);
        fill(0.88, 0.90, 0.92);
        box(0.028, totalH / segs * 1.12, 0.028);
        pop();
      }
    }
  }
}
