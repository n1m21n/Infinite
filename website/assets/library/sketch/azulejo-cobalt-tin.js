// Azulejo Cobalt Tin - Infinite Library (Sketch 2D)
param("tiles", 5, 3, 8);
param("glaze", 0.65, 0.1, 1.0);
param("pulse", 0.3, 0.0, 1.0);
param("crazing", 0.4, 0.0, 1.0);

function draw(t) {
  // Warm terracotta mortar ground (#9E6242)
  background(0.620, 0.384, 0.259);
  const w = width;
  const h = height;
  const pad = w * 0.055;
  const pw = w - pad * 2;
  const ph = h - pad * 2;
  const n = Math.floor(tiles);
  const gap = pw * 0.012;
  const cell = (pw - gap * (n - 1)) / n;

  for (let gy = 0; gy < n; gy++) {
    for (let gx = 0; gx < n; gx++) {
      const x = pad + gx * (cell + gap);
      const y = pad + gy * (cell + gap);
      const cx = x + cell * 0.5;
      const cy = y + cell * 0.5;

      // Tin-glazed ivory ceramic body (#F3EFE4)
      noStroke();
      fill(0.953, 0.937, 0.894);
      rect(x, y, cell, cell);

      // Subtle ceramic bevel highlight
      noFill();
      stroke(1.0, 0.99, 0.96, 0.7);
      strokeWeight(1.5);
      rect(x + 1.5, y + 1.5, cell - 3, cell - 3);

      // Cobalt quarter-circle corner fans
      const r1 = cell * (0.46 + 0.02 * sin(t * 0.5 + gx + gy) * pulse);
      const r2 = cell * 0.32;
      const r3 = cell * 0.17;
      const corners = [
        [x, y, 0, PI * 0.5],
        [x + cell, y, PI * 0.5, PI],
        [x + cell, y + cell, PI, PI * 1.5],
        [x, y + cell, PI * 1.5, PI * 2.0]
      ];

      for (let c = 0; c < 4; c++) {
        const kx = corners[c][0];
        const ky = corners[c][1];
        const a0 = corners[c][2];
        const a1 = corners[c][3];

        // Outer cobalt arc band
        noFill();
        stroke(0.075, 0.204, 0.431, 0.92);
        strokeWeight(cell * 0.055);
        beginShape();
        for (let s = 0; s <= 14; s++) {
          const a = a0 + (a1 - a0) * (s / 14);
          vertex(kx + cos(a) * r1, ky + sin(a) * r1);
        }
        endShape();

        // Mid cerulean arc
        stroke(0.208, 0.404, 0.686, 0.78 * glaze);
        strokeWeight(cell * 0.032);
        beginShape();
        for (let s = 0; s <= 14; s++) {
          const a = a0 + (a1 - a0) * (s / 14);
          vertex(kx + cos(a) * r2, ky + sin(a) * r2);
        }
        endShape();

        // Inner cobalt corner dot
        noStroke();
        fill(0.075, 0.204, 0.431, 0.9);
        const mx = kx + cos((a0 + a1) * 0.5) * r3;
        const my = ky + sin((a0 + a1) * 0.5) * r3;
        circle(mx, my, cell * 0.065);
      }

      // Central cobalt floral diamond medallion
      const md = cell * (0.14 + 0.012 * cos(t * 0.6 + gx - gy) * pulse);
      noStroke();
      push();
      translate(cx, cy);
      rotate(PI * 0.25);
      fill(0.075, 0.204, 0.431, 0.92);
      rect(-md, -md, md * 2, md * 2);
      pop();

      fill(0.953, 0.937, 0.894);
      circle(cx, cy, cell * 0.09);

      // Delicate glaze crazing lines
      stroke(0.32, 0.42, 0.56, 0.14 * crazing);
      strokeWeight(0.8);
      line(x + cell * 0.18, y + cell * 0.08, x + cell * 0.42, y + cell * 0.34);
      line(x + cell * 0.82, y + cell * 0.22, x + cell * 0.61, y + cell * 0.58);
    }
  }
}