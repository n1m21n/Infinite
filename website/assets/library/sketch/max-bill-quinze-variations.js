// Max Bill Quinze Variations - Infinite Library (Sketch 2D)
param("orders", 6, 3, 9);
param("rotation", 0.35, 0.0, 1.5);
param("spread", 0.78, 0.45, 0.95);
param("breath", 0.15, 0.0, 0.5);

function draw(t) {
  const w = width;
  const h = height;
  // Warm archival rag paper (#F2EFE9)
  background(0.949, 0.937, 0.914);

  const cx = w * 0.5;
  const cy = h * 0.5;
  const R = min(w, h) * 0.41 * spread;

  // Fine Swiss construction grid & circumscribing circle
  strokeWeight(1.0);
  stroke(0.18, 0.19, 0.22, 0.22);
  noFill();
  circle(cx, cy, R * 2.18);
  line(w * 0.08, cy, w * 0.92, cy);
  line(cx, h * 0.08, cx, h * 0.92);
  line(w * 0.14, h * 0.14, w * 0.86, h * 0.86);
  line(w * 0.86, h * 0.14, w * 0.14, h * 0.86);

  const palette = [
    [0.106, 0.286, 0.541], // Cobalt blue (#1B498A)
    [0.549, 0.231, 0.169], // Vermilion terracotta (#8C3B2B)
    [0.878, 0.647, 0.149], // Cadmium ochre (#E0A526)
    [0.145, 0.388, 0.314], // Deep verdigris (#256350)
    [0.094, 0.102, 0.125], // Zurich graphite (#181A20)
    [0.780, 0.365, 0.220]  // Burnt sienna
  ];

  const nOrders = Math.floor(orders);
  // Nested regular polygons from octagon down to triangle
  for (let k = 0; k < nOrders; k++) {
    const sides = 3 + (nOrders - 1 - k);
    const u = k / max(1, nOrders - 1);
    const rad = R * (1.0 - u * 0.68) * (1.0 + 0.04 * sin(t * 0.8 + k) * breath);
    const ang0 = -PI * 0.5 + k * rotation + t * 0.12 * (k % 2 === 0 ? 1 : -1);
    const col = palette[k % palette.length];

    // Filled polygon plane
    fill(col[0], col[1], col[2], 0.88);
    stroke(0.949, 0.937, 0.914, 0.95);
    strokeWeight(2.4);
    beginShape();
    for (let s = 0; s < sides; s++) {
      const a = ang0 + (s / sides) * TAU;
      vertex(cx + cos(a) * rad, cy + sin(a) * rad);
    }
    endShape(CLOSE);

    // Radiating construction chords from vertices
    stroke(0.094, 0.102, 0.125, 0.32);
    strokeWeight(1.0);
    for (let s = 0; s < sides; s++) {
      const a = ang0 + (s / sides) * TAU;
      line(cx, cy, cx + cos(a) * rad, cy + sin(a) * rad);
    }
  }

  // Asymmetric corner Swiss index bars
  noStroke();
  const bars = [
    [0.08, 0.08, 0.16, 0.018, palette[0]],
    [0.08, 0.106, 0.09, 0.012, palette[1]],
    [0.76, 0.895, 0.16, 0.018, palette[4]],
    [0.83, 0.872, 0.09, 0.012, palette[2]]
  ];
  for (let b = 0; b < bars.length; b++) {
    const br = bars[b];
    fill(br[4][0], br[4][1], br[4][2], 0.94);
    rect(w * br[0], h * br[1], w * br[2], h * br[3]);
  }
}