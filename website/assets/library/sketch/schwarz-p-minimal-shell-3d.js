// Schwarz P Minimal Shell 3D - Infinite Library (Sketch 3D)
param("cells", 2, 1, 3);
param("arch", 0.32, 0.18, 0.46);
param("drift", 0.30, 0.0, 1.0);

function draw(t) {
  push();
  scale(0.68);
  rotateX(0.38 + 0.08 * sin(t * 0.32 * drift));
  rotateY(0.55 + t * 0.22 * drift);

  // Dark basalt architectural plinth
  push();
  translate(0, -1.25, 0);
  fill(0.11, 0.12, 0.14);
  box(3.1, 0.12, 3.1);
  pop();

  const n = Math.floor(cells);
  const step = 1.15;
  const off = (n - 1) * 0.5 * step;

  // Discretized Schwarz P saddle-node lattice (cos(x)+cos(y)+cos(z)=0)
  for (let ix = 0; ix < n; ix++) {
    for (let iy = 0; iy < n; iy++) {
      for (let iz = 0; iz < n; iz++) {
        const cx = ix * step - off;
        const cy = iy * step - off * 0.5;
        const cz = iz * step - off;

        // 6 orthogonal tubular necks per Schwarz P unit cell
        for (let k = 0; k < 6; k++) {
          const dir = k < 2 ? 0 : k < 4 ? 1 : 2;
          const sgn = k % 2 === 0 ? 1 : -1;
          for (let s = 0; s < 5; s++) {
            const u = (s + 0.5) / 5.0;
            const d = (0.18 + u * 0.36) * step * sgn;
            const rad = arch * (1.0 - 0.35 * sin(u * PI));
            push();
            if (dir === 0) {
              translate(cx + d, cy, cz);
              rotateZ(PI * 0.5);
            } else if (dir === 1) {
              translate(cx, cy + d, cz);
            } else {
              translate(cx, cy, cz + d);
              rotateX(PI * 0.5);
            }
            // Exterior porcelain shell vs chartreuse-brass interior rim
            if (s === 4) {
              fill(0.77, 0.76, 0.12);
            } else {
              fill(0.88 - s * 0.03, 0.87 - s * 0.03, 0.84 - s * 0.03);
            }
            cylinder(rad, 0.11 * step, 14);
            pop();
          }
        }

        // Central minimal-surface saddle collar
        push();
        translate(cx, cy, cz);
        fill(0.82, 0.81, 0.78);
        torus(arch * 0.86, arch * 0.24, 16, 12);
        rotateX(PI * 0.5);
        torus(arch * 0.86, arch * 0.24, 16, 12);
        pop();
      }
    }
  }

  pop();
}
