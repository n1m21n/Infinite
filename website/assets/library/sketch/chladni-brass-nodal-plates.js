// Chladni Brass Nodal Plates - Infinite Library (Sketch 2D)
param("modeN", 3, 2, 6);
param("modeM", 5, 2, 7);
param("grain", 26, 14, 38);
param("drift", 0.22, 0.0, 0.8);

function draw(t) {
  const w = width;
  const h = height;
  // Obsidian laboratory ground (#070606)
  background(0.027, 0.024, 0.024);

  const n = Math.floor(modeN);
  const m = Math.floor(modeM);
  const res = Math.floor(grain);

  // Rosewood bench plinth at bottom
  noStroke();
  fill(0.22, 0.11, 0.06, 0.95);
  rect(w * 0.07, h * 0.84, w * 0.86, h * 0.07);
  fill(0.34, 0.18, 0.10, 0.90);
  rect(w * 0.09, h * 0.825, w * 0.82, h * 0.018);

  const centers = [
    [w * 0.29, h * 0.30, 4, 0.7854],   // Square
    [w * 0.71, h * 0.30, 8, 0.0],      // Octagram / 8-gon
    [w * 0.29, h * 0.62, 5, -0.314],   // Pentagon
    [w * 0.71, h * 0.62, 8, 0.3927],   // Octagon
  ];

  const plateR = w * 0.155;

  for (let p = 0; p < 4; p++) {
    const cx = centers[p][0];
    const cy = centers[p][1];
    const sides = centers[p][2];
    const rot = centers[p][3];

    // Turned rosewood pedestal stem below plate
    noStroke();
    fill(0.26, 0.13, 0.07, 0.9);
    rect(cx - w * 0.016, cy, w * 0.032, h * 0.20);

    // Brass plate body
    push();
    translate(cx, cy);
    rotate(rot + sin(t * drift + p) * 0.03);
    fill(0.58, 0.45, 0.20, 0.96);
    strokeWeight(2.5);
    stroke(0.88, 0.75, 0.42, 0.95);
    beginShape();
    const verts = p === 1 ? 16 : sides;
    for (let k = 0; k < verts; k++) {
      const a = (k * TAU) / verts;
      const r = (p === 1 && k % 2 === 1) ? plateR * 0.68 : plateR;
      vertex(cos(a) * r, sin(a) * r);
    }
    endShape(CLOSE);

    // Inner brass bevel ring
    noFill();
    strokeWeight(1.2);
    stroke(0.95, 0.86, 0.58, 0.55);
    circle(0, 0, plateR * 0.56);

    // Chladni quartz sand nodal eigenmode dots: |cos(n*pi*x)*cos(m*pi*y) - cos(m*pi*x)*cos(n*pi*y)| < tol
    noStroke();
    const nn = n + (p % 2);
    const mm = m + (p > 1 ? 1 : 0);
    const phase = t * drift * 0.8 + p * 0.7;
    const step = (plateR * 1.45) / res;
    for (let ix = -res; ix <= res; ix += 2) {
      for (let iy = -res; iy <= res; iy += 2) {
        const x = (ix / res) * 0.88;
        const y = (iy / res) * 0.88;
        const rNorm = sqrt(x * x + y * y);
        if (rNorm > 0.76) continue;
        const v1 = cos(nn * 3.14159 * x + phase * 0.2) * cos(mm * 3.14159 * y);
        const v2 = cos(mm * 3.14159 * x) * cos(nn * 3.14159 * y - phase * 0.2);
        const nodal = abs(v1 - v2);
        if (nodal < 0.24) {
          const alpha = 1.0 - nodal / 0.24;
          fill(0.97, 0.91, 0.72, 0.45 + 0.55 * alpha);
          circle(x * plateR * 0.95, y * plateR * 0.95, step * (0.42 + 0.35 * alpha));
        }
      }
    }

    // Center brass mounting nut
    fill(0.86, 0.72, 0.36, 1.0);
    circle(0, 0, plateR * 0.085);
    fill(0.25, 0.18, 0.07, 1.0);
    circle(0, 0, plateR * 0.035);
    pop();
  }
}