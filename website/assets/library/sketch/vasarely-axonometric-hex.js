// Vasarely Axonometric Hex - Infinite Library (Sketch 2D)
param("rings", 4, 2, 6);
param("warp", 0.28, 0.0, 0.7);
param("phase", 0.4, 0.0, 1.0);
param("grout", 2.2, 0.5, 5.0);

function draw(t) {
  // Deep indigo architectural ground (#0C1124)
  background(0.047, 0.067, 0.141);
  const w = width;
  const h = height;
  const cx = w * 0.5;
  const cy = h * 0.5;
  const r = min(w, h) * 0.088;
  const dx = r * 1.73205;
  const dy = r * 1.5;

  const n = floor(rings);
  const pulse = sin(t * 0.9) * 0.15 * phase;

  // Isometric hexagon ring lattice with radial bulge
  for (let q = -n; q <= n; q++) {
    for (let s = -n; s <= n; s++) {
      const rCoord = -q - s;
      if (abs(q) > n || abs(s) > n || abs(rCoord) > n) continue;

      let px = cx + dx * (q + s * 0.5);
      let py = cy + dy * s;
      const dist = sqrt((px - cx) * (px - cx) + (py - cy) * (py - cy));
      const normD = dist / (min(w, h) * 0.46);
      const bulge = 1.0 + warp * (1.0 - normD) * cos(normD * 3.14159 - t * 0.8);
      px = cx + (px - cx) * bulge;
      py = cy + (py - cy) * bulge;

      const rad = r * (0.94 - 0.12 * normD + pulse * (1.0 - normD) * 0.2);
      const flip = ((q - s) % 2 === 0) ? 1 : -1;

      // Three isometric rhombus faces per cube
      const pts = [];
      for (let k = 0; k < 6; k++) {
        const a = (k * PI) / 3.0 + PI / 6.0;
        pts.push([px + cos(a) * rad, py + sin(a) * rad]);
      }

      // Top face (ice periwinkle #DCE6F7 / #7AA2E3)
      noStroke();
      if (flip > 0) {
        fill(0.863, 0.902, 0.969);
      } else {
        fill(0.478, 0.635, 0.890);
      }
      quad(px, py, pts[4][0], pts[4][1], pts[5][0], pts[5][1], pts[0][0], pts[0][1]);

      // Left face (cobalt #2D4FA3)
      fill(0.176, 0.310, 0.639);
      quad(px, py, pts[0][0], pts[0][1], pts[1][0], pts[1][1], pts[2][0], pts[2][1]);

      // Right face (deep indigo #16224A)
      fill(0.086, 0.133, 0.290);
      quad(px, py, pts[2][0], pts[2][1], pts[3][0], pts[3][1], pts[4][0], pts[4][1]);

      // Crisp ceramic tile grout lines
      noFill();
      stroke(0.047, 0.067, 0.141, 0.92);
      strokeWeight(grout);
      beginShape();
      for (let k = 0; k < 6; k++) vertex(pts[k][0], pts[k][1]);
      endShape(CLOSE);

      line(px, py, pts[0][0], pts[0][1]);
      line(px, py, pts[2][0], pts[2][1]);
      line(px, py, pts[4][0], pts[4][1]);
    }
  }

  // Outer fine drafting frame
  noFill();
  stroke(0.478, 0.635, 0.890, 0.35);
  strokeWeight(1.5);
  const m = w * 0.055;
  rect(m, m, w - m * 2, h - m * 2);
}
