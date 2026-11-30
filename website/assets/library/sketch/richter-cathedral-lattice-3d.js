// Richter Cathedral Lattice 3D - Infinite Library (Sketch 3D)
param("cols", 10, 6, 16);
param("rows", 14, 8, 20);
param("sway", 0.22, 0.0, 0.7);

function draw(t) {
  const c = floor(cols);
  const r = floor(rows);
  rotateY(-0.38 + sin(t * sway) * 0.22);
  rotateX(0.14);

  // Dark basalt cathedral lancet mullions & framing piers
  const totalW = 2.6;
  const totalH = 3.2;
  const cw = totalW / c;
  const ch = totalH / r;

  for (let x = 0; x <= c; x += 2) {
    push();
    translate((x - c * 0.5) * cw, 0, 0);
    fill(0.11, 0.12, 0.14);
    box(0.055, totalH + 0.15, 0.18);
    pop();
  }

  // Polychrome stained-glass mosaic tiles with slight depth relief
  for (let iy = 0; iy < r; iy++) {
    for (let ix = 0; ix < c; ix++) {
      const hVal = abs(sin((ix * 12.9898 + iy * 78.233) * 1.13));
      const px = (ix + 0.5 - c * 0.5) * cw;
      const py = (iy + 0.5 - r * 0.5) * ch;
      const pz = (hVal - 0.5) * 0.08 + 0.02 * sin(t * 0.8 + ix * 0.4 + iy * 0.3);

      push();
      translate(px, py, pz);
      if (hVal < 0.20) {
        fill(0.784, 0.243, 0.231); // ruby crimson
      } else if (hVal < 0.40) {
        fill(0.157, 0.329, 0.604); // cobalt blue
      } else if (hVal < 0.60) {
        fill(0.851, 0.635, 0.204); // amber gold
      } else if (hVal < 0.78) {
        fill(0.180, 0.490, 0.357); // emerald green
      } else {
        fill(0.890, 0.867, 0.816); // warm leadlight ivory
      }
      box(cw * 0.86, ch * 0.86, 0.055);
      pop();
    }
  }
}
