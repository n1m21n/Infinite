// Salford Diffuser Arc 3D - Infinite Library (Sketch 3D)
param("wedges", 5, 3, 7);
param("arcCapsules", 11, 5, 17);
param("sweep", 0.22, 0.0, 0.6);

function draw(t) {
  const n = Math.floor(wedges);
  const span = 2.6;
  const step = span / n;

  push();
  rotateX(0.42 + 0.06 * sin(t * 0.4));
  rotateY(0.62 + t * sweep * 0.3);

  // Tensioned wire-mesh floor rails
  for (let i = -5; i <= 5; i++) {
    push();
    translate(0, -0.82, i * 0.24);
    fill(0.32, 0.34, 0.38);
    box(span + 0.2, 0.015, 0.015);
    pop();
    push();
    translate(i * 0.24, -0.82, 0);
    fill(0.32, 0.34, 0.38);
    box(0.015, 0.015, span + 0.2);
    pop();
  }

  // Alternating orthogonal 3-wedge acoustic foam clusters on back & left walls
  for (let i = 0; i < n; i++) {
    for (let j = 0; j < n; j++) {
      const cx = -span * 0.5 + (i + 0.5) * step;
      const cy = -0.58 + (j + 0.5) * (1.7 / n);
      const horiz = ((i + j) % 2 === 0);
      const warm = 0.72 + 0.14 * sin(i * 1.1 + j * 0.7);

      // Back wall cluster
      for (let w = -1; w <= 1; w++) {
        push();
        translate(cx + (horiz ? 0 : w * step * 0.28), cy + (horiz ? w * step * 0.24 : 0), -span * 0.48);
        fill(warm * 0.92, warm * 0.72, warm * 0.38);
        if (horiz) {
          box(step * 0.88, step * 0.22, 0.32);
        } else {
          box(step * 0.22, step * 0.88, 0.32);
        }
        pop();
      }

      // Left wall cluster
      for (let w = -1; w <= 1; w++) {
        push();
        translate(-span * 0.48, cy + (horiz ? w * step * 0.24 : 0), cx + (horiz ? 0 : w * step * 0.28));
        fill(warm * 0.85, warm * 0.65, warm * 0.33);
        if (horiz) {
          box(0.32, step * 0.22, step * 0.88);
        } else {
          box(0.32, step * 0.88, step * 0.22);
        }
        pop();
      }
    }
  }

  // Semicircular microphone calibration arc over central specimen
  const caps = Math.floor(arcCapsules);
  const arcR = 0.98;
  for (let k = 0; k < caps; k++) {
    const u = k / max(1, caps - 1);
    const a = u * 3.14159;
    const ax = cos(a) * arcR;
    const ay = -0.68 + sin(a) * arcR;
    push();
    translate(ax, ay, 0.15);
    rotateZ(a - 1.5708);
    fill(0.76, 0.79, 0.84);
    box(0.035, 0.14, 0.035);
    // Microphone capsule pointing toward diffuser
    translate(0, -0.09, 0);
    fill(0.14, 0.15, 0.18);
    cylinder(0.025, 0.10, 8);
    pop();
  }

  // Central QRD skyline acoustic diffuser specimen on pedestal
  const qrd = [0, 1, 4, 2, 2, 4, 1];
  for (let x = 0; x < 7; x++) {
    for (let z = 0; z < 5; z++) {
      const h = 0.06 + ((qrd[x] + z) % 5) * 0.055;
      push();
      translate((x - 3) * 0.085, -0.78 + h * 0.5, 0.15 + (z - 2) * 0.085);
      fill(0.86, 0.38, 0.22);
      box(0.072, h, 0.072);
      pop();
    }
  }

  pop();
}