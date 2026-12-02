// Riley Chromatic Cadence - Infinite Library (Sketch 2D)
param("columns", 34, 16, 56);
param("undulation", 0.38, 0.0, 1.0);
param("cadence", 0.25, 0.0, 0.8);
param("grain", 0.32, 0.0, 1.0);

function draw(t) {
  // Warm linen gallery ground (#EAE3D6)
  background(0.918, 0.890, 0.839);
  const w = width;
  const h = height;
  const margin = min(w, h) * 0.065;
  const innerW = w - margin * 2;
  const innerH = h - margin * 2;
  const nCols = floor(columns);
  const ph = t * cadence;

  // Sea Cloud inspired chromatic palette: cerulean, coral, cadmium, slate-blue, ivory, charcoal
  const pal = [
    [0.349, 0.678, 0.788], // cerulean cyan
    [0.863, 0.486, 0.431], // warm coral
    [0.945, 0.725, 0.169], // cadmium yellow
    [0.459, 0.569, 0.796], // periwinkle slate
    [0.949, 0.933, 0.894], // warm ivory
    [0.118, 0.129, 0.149], // deep charcoal accent
    [0.620, 0.792, 0.824], // pale seafoam
    [0.839, 0.624, 0.565], // dusty terracotta
  ];

  // Compute harmonic variable stripe widths
  const widths = [];
  let sumW = 0;
  for (let i = 0; i < nCols; i++) {
    const u = i / nCols;
    const mod = 0.55 + 0.45 * sin(u * TAU * 3.0 + ph) * cos(u * TAU * 2.0 - ph * 0.6);
    const cw = 0.65 + 0.75 * mod;
    widths.push(cw);
    sumW += cw;
  }

  // Pass 1: Segmented vertical chromatic bands with gentle horizontal optical wave
  const rows = 44;
  const rowH = innerH / rows;
  noStroke();
  let xAcc = margin;
  for (let i = 0; i < nCols; i++) {
    const colW = (widths[i] / sumW) * innerW;
    const cIdx = (i * 3 + floor(i / 5)) % pal.length;
    const c = pal[cIdx];
    const cNext = pal[(cIdx + 2) % pal.length];

    for (let r = 0; r < rows; r++) {
      const v = r / rows;
      const wave = sin(v * TAU * 1.5 + i * 0.42 + ph) * undulation * colW * 0.42;
      const lumShift = 0.92 + 0.08 * cos(v * TAU * 2.0 + i * 0.7 + ph);
      const blend = 0.15 * (0.5 + 0.5 * sin(v * PI * 3.0 + i * 0.9));
      const cr = (c[0] * (1 - blend) + cNext[0] * blend) * lumShift;
      const cg = (c[1] * (1 - blend) + cNext[1] * blend) * lumShift;
      const cb = (c[2] * (1 - blend) + cNext[2] * blend) * lumShift;
      fill(cr, cg, cb, 0.96);
      rect(xAcc + wave, margin + r * rowH, colW + 1.2, rowH + 1.0);
    }
    xAcc += colW;
  }

  // Pass 2: Fine counter-rhythm dark hairlines at golden-ratio intervals
  stroke(0.08, 0.09, 0.11, 0.65);
  strokeWeight(1.4);
  xAcc = margin;
  for (let i = 0; i < nCols; i++) {
    const colW = (widths[i] / sumW) * innerW;
    if (i % 5 === 2) {
      beginShape();
      for (let r = 0; r <= rows; r++) {
        const v = r / rows;
        const wave = sin(v * TAU * 1.5 + i * 0.42 + ph) * undulation * colW * 0.42;
        vertex(xAcc + wave, margin + r * rowH);
      }
      endShape();
    }
    xAcc += colW;
  }

  // Pass 3: Subtle linen canvas weave micro-grain
  if (grain > 0.02) {
    stroke(0.96, 0.94, 0.90, 0.11 * grain);
    strokeWeight(1.0);
    for (let y = margin; y < h - margin; y += 6) {
      line(margin, y, w - margin, y);
    }
  }
}
