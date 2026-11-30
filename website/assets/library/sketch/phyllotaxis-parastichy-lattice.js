// Phyllotaxis Parastichy Lattice - Infinite Library (Sketch 2D)
param("seeds", 340, 140, 480);
param("twist", 0.0, -0.04, 0.04);
param("spread", 0.44, 0.32, 0.52);
param("drift", 0.15, 0.0, 0.6);

function draw(t) {
  // Deep espresso-umber botanical plate ground (#18110C)
  background(0.094, 0.067, 0.047);
  const w = width;
  const h = height;
  const cx = w * 0.5;
  const cy = h * 0.5;
  const maxR = min(w, h) * spread;
  const N = floor(seeds);
  const golden = 2.399963229728653 + twist + sin(t * drift) * 0.0025;

  // Warm parchment calibration rings
  noFill();
  stroke(0.92, 0.88, 0.80, 0.16);
  strokeWeight(1.0);
  circle(cx, cy, maxR * 1.06);
  circle(cx, cy, maxR * 0.72);
  circle(cx, cy, maxR * 0.36);

  // Opposing 21 and 34 parastichy spiral arcs
  strokeWeight(0.85);
  for (let i = 0; i < N; i++) {
    const r1 = maxR * sqrt((i + 0.5) / N);
    const a1 = i * golden;
    const x1 = cx + cos(a1) * r1;
    const y1 = cy + sin(a1) * r1;
    if (i + 21 < N) {
      const r2 = maxR * sqrt((i + 21 + 0.5) / N);
      const a2 = (i + 21) * golden;
      stroke(0.898, 0.757, 0.345, 0.24);
      line(x1, y1, cx + cos(a2) * r2, cy + sin(a2) * r2);
    }
    if (i + 34 < N) {
      const r3 = maxR * sqrt((i + 34 + 0.5) / N);
      const a3 = (i + 34) * golden;
      stroke(0.75, 0.45, 0.22, 0.22);
      line(x1, y1, cx + cos(a3) * r3, cy + sin(a3) * r3);
    }
  }

  // Graduated florets in ochre-gold, burnt sienna, and ivory
  for (let i = 0; i < N; i++) {
    const u = i / max(1, N - 1);
    const r = maxR * sqrt((i + 0.5) / N);
    const a = i * golden;
    const x = cx + cos(a) * r;
    const y = cy + sin(a) * r;
    const sz = max(2.8, (1.0 - u * 0.38) * (maxR * 0.042));

    noStroke();
    if (i % 5 === 0) {
      fill(0.961, 0.929, 0.859, 0.92); // ivory highlight
    } else if (i % 2 === 0) {
      fill(0.898, 0.757, 0.345, 0.90); // ochre gold
    } else {
      fill(0.545, 0.322, 0.165, 0.92); // roasted sienna
    }
    circle(x, y, sz);

    noFill();
    stroke(0.094, 0.067, 0.047, 0.75);
    strokeWeight(1.1);
    circle(x, y, sz);
  }

  // Outer specimen degree ticks
  stroke(0.92, 0.88, 0.80, 0.45);
  for (let k = 0; k < 72; k++) {
    const a = (k / 72) * TAU;
    const rIn = maxR * 1.07;
    const rOut = maxR * (k % 6 === 0 ? 1.13 : 1.095);
    strokeWeight(k % 6 === 0 ? 1.6 : 0.8);
    line(cx + cos(a) * rIn, cy + sin(a) * rIn, cx + cos(a) * rOut, cy + sin(a) * rOut);
  }
}