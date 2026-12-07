// Molnar Slit Interruptions - Infinite Library (Sketch 2D)
param("cells", 22, 12, 34);
param("gap", 0.28, 0.05, 0.65);
param("angle", 0.785, 0.0, 1.57);
param("jitter", 0.22, 0.0, 0.8);

function hash2(x, y) {
  const s = sin(x * 127.1 + y * 311.7) * 43758.5453;
  return s - floor(s);
}

function draw(t) {
  const w = width;
  const h = height;
  // Warm archival rag paper
  background(0.90, 0.885, 0.855);

  const margin = min(w, h) * 0.11;
  const span = min(w, h) - margin * 2.0;
  const n = Math.floor(cells);
  const step = span / n;
  const ox = (w - span) * 0.5;
  const oy = (h - span) * 0.5;

  // Fine architectural datum grid
  stroke(0.10, 0.11, 0.13, 0.10);
  strokeWeight(1.0);
  for (let i = 0; i <= n; i += 2) {
    const p = ox + i * step;
    line(p, oy * 0.65, p, oy + span + oy * 0.35);
    const q = oy + i * step;
    line(ox * 0.65, q, ox + span + ox * 0.35, q);
  }

  // Primary plotter slit matrix with stochastic interruptions
  const subLines = 3;
  for (let gy = 0; gy < n; gy++) {
    for (let gx = 0; gx < n; gx++) {
      const hVal = hash2(gx + 1.3, gy + 2.7);
      const wave = 0.5 + 0.5 * sin(gx * 0.32 - gy * 0.28 + t * 0.45);
      if (hVal < gap * (0.55 + 0.75 * wave)) {
        // Vermilion calibration tick on selected interrupted cells
        if (hVal < gap * 0.18) {
          const cx = ox + (gx + 0.5) * step;
          const cy = oy + (gy + 0.5) * step;
          stroke(0.851, 0.290, 0.169, 0.88);
          strokeWeight(2.0);
          line(cx - step * 0.18, cy, cx + step * 0.18, cy);
          line(cx, cy - step * 0.18, cx, cy + step * 0.18);
        }
        continue;
      }

      const cx = ox + (gx + 0.5) * step;
      const cy = oy + (gy + 0.5) * step;
      const theta = angle + (hash2(gy * 3.1, gx * 1.7) - 0.5) * jitter + 0.08 * sin(t * 0.6 + gx * 0.25 + gy * 0.2);

      push();
      translate(cx, cy);
      rotate(theta);
      for (let s = 0; s < subLines; s++) {
        const u = (s - (subLines - 1) * 0.5) * step * 0.24;
        const len = step * (0.42 - 0.06 * abs(s - 1));
        stroke(0.102, 0.110, 0.133, 0.90);
        strokeWeight(s === 1 ? 3.2 : 2.0);
        line(-len, u, len, u);
      }
      pop();
    }
  }

  // Perimeter registration frame
  noFill();
  stroke(0.102, 0.110, 0.133, 0.55);
  strokeWeight(1.5);
  rect(ox - step * 0.35, oy - step * 0.35, span + step * 0.7, span + step * 0.7);
}
