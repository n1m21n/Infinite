// Risograph Halftone Overprint - Infinite Library (Sketch 2D)
param("gridN", 22, 14, 32);
param("misreg", 0.38, 0.0, 1.0);
param("contrast", 0.78, 0.4, 1.0);
param("phase", 0.25, 0.0, 1.0);

function draw(t) {
  // Warm off-white zine paper stock (#F3EDE2)
  background(0.953, 0.929, 0.886);
  const w = width;
  const h = height;
  const margin = min(w, h) * 0.075;
  const innerW = w - margin * 2;
  const innerH = h - margin * 2;
  const n = floor(gridN);
  const step = innerW / n;
  const ph = t * 0.30 + phase * TAU;
  const shift = misreg * step * 0.42;

  noStroke();

  // Pass 1: Fluorescent Vermilion-Orange Drum (#EB4E27) halftone field
  for (let r = 0; r < n; r++) {
    for (let c = 0; c < n; c++) {
      const u = (c + 0.5) / n - 0.5;
      const v = (r + 0.5) / n - 0.5;
      const dist = sqrt(u * u + v * v);
      const wave = 0.5 + 0.5 * sin(dist * 14.0 - ph + atan2(v, u) * 2.0);
      const rad = step * (0.12 + 0.40 * wave * contrast);
      const cx = margin + (c + 0.5) * step - shift;
      const cy = margin + (r + 0.5) * step - shift * 0.6;
      fill(0.922, 0.306, 0.153, 0.84);
      circle(cx, cy, rad);
    }
  }

  // Pass 2: Deep Cobalt Ink Drum (#1A3B8E) rotated interference screen
  for (let r = 0; r < n; r++) {
    for (let c = 0; c < n; c++) {
      const u = (c + 0.5) / n - 0.5;
      const v = (r + 0.5) / n - 0.5;
      const band = 0.5 + 0.5 * cos((u * 0.86 - v * 0.50) * 16.0 + ph * 0.8);
      if (band < 0.22) continue;
      const rad = step * (0.10 + 0.36 * band * contrast);
      const cx = margin + (c + 0.5) * step + shift * 0.9;
      const cy = margin + (r + 0.5) * step + shift * 0.7;
      fill(0.102, 0.231, 0.557, 0.76);
      circle(cx, cy, rad);
    }
  }

  // Pass 3: Bold Charcoal Ink (#1A1918) geometric zine stencil bars
  fill(0.102, 0.098, 0.094, 0.92);
  rect(margin, margin + innerH * 0.46, innerW * 0.62, innerH * 0.055);
  rect(margin + innerW * 0.66, margin + innerH * 0.14, innerW * 0.045, innerH * 0.72);

  // Registration crop marks & color calibration swatches
  stroke(0.102, 0.098, 0.094, 0.85);
  strokeWeight(1.8);
  const cm = 14;
  const corners = [
    [margin, margin],
    [w - margin, margin],
    [margin, h - margin],
    [w - margin, h - margin]
  ];
  for (let i = 0; i < 4; i++) {
    const x = corners[i][0];
    const y = corners[i][1];
    line(x - cm, y, x + cm, y);
    line(x, y - cm, x, y + cm);
  }

  noStroke();
  fill(0.922, 0.306, 0.153);
  rect(margin, h - margin * 0.55, 22, 10);
  fill(0.102, 0.231, 0.557);
  rect(margin + 28, h - margin * 0.55, 22, 10);
  fill(0.102, 0.098, 0.094);
  rect(margin + 56, h - margin * 0.55, 22, 10);
}