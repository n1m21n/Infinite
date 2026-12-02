// Akzidenz Modular Specimen - Infinite Library (Sketch 2D)
param("modules", 6, 4, 10);
param("weight", 0.68, 0.3, 1.0);
param("offset", 0.25, 0.0, 1.0);
param("rhythm", 0.40, 0.0, 1.0);

function draw(t) {
  // Warm Swiss newsprint ground (#EFE9DC)
  background(0.937, 0.914, 0.863);
  const w = width;
  const h = height;
  const margin = min(w, h) * 0.075;
  const innerW = w - margin * 2;
  const innerH = h - margin * 2;
  const nM = floor(modules);
  const cell = innerW / nM;
  const ph = t * 0.25 + offset * TAU;

  // Hairline Swiss editorial grid
  stroke(0.12, 0.12, 0.12, 0.22);
  strokeWeight(1.0);
  for (let i = 0; i <= nM; i++) {
    const x = margin + i * cell;
    line(x, margin * 0.65, x, h - margin * 0.65);
  }
  for (let j = 0; j <= nM; j++) {
    const y = margin + j * cell;
    line(margin * 0.65, y, w - margin * 0.65, y);
  }

  // Pass 1: Bold grotesque-inspired geometric counterforms in charcoal (#171717)
  noStroke();
  const barW = cell * (0.22 + 0.14 * weight);
  for (let r = 0; r < nM; r++) {
    for (let c = 0; c < nM; c++) {
      const x = margin + c * cell;
      const y = margin + r * cell;
      const sel = (r * 3 + c * 5 + floor(ph * 0.5)) % 7;

      if (sel === 0 || sel === 1) {
        // Large grotesque 'O' / 'C' counterform
        fill(0.090, 0.090, 0.094);
        circle(x + cell * 0.5, y + cell * 0.5, cell * 0.42);
        fill(0.937, 0.914, 0.863);
        circle(x + cell * 0.5, y + cell * 0.5, cell * (0.22 - 0.06 * weight));
        if (sel === 1) {
          rect(x + cell * 0.5, y + cell * 0.35, cell * 0.48, cell * 0.30);
        }
      } else if (sel === 2) {
        // Asymmetric grotesque stem + shoulder bar
        fill(0.090, 0.090, 0.094);
        rect(x + cell * 0.10, y + cell * 0.08, barW, cell * 0.84);
        rect(x + cell * 0.10, y + cell * 0.08, cell * 0.78, barW * 0.72);
      } else if (sel === 3) {
        // Vermilion accent block (#D43822)
        fill(0.831, 0.220, 0.133, 0.92);
        rect(x + cell * 0.08, y + cell * 0.08, cell * 0.84, cell * 0.84);
        fill(0.937, 0.914, 0.863);
        circle(x + cell * 0.5, y + cell * 0.5, cell * 0.18);
      } else if (sel === 4) {
        // Monospace tabular index bars
        fill(0.11, 0.24, 0.46, 0.90); // Swiss cobalt
        const bars = 4;
        const bh = (cell * 0.76) / bars;
        for (let b = 0; b < bars; b++) {
          const bw = cell * (0.35 + 0.45 * (0.5 + 0.5 * sin(ph + b * 1.1 + r)));
          rect(x + cell * 0.10, y + cell * 0.12 + b * bh, bw, bh * 0.55);
        }
      } else if (sel === 5) {
        // Diagonal slash / typographic stroke
        stroke(0.090, 0.090, 0.094);
        strokeWeight(barW * 0.62);
        line(x + cell * 0.15, y + cell * 0.85, x + cell * 0.85, y + cell * 0.15);
        noStroke();
      }
    }
  }

  // Pass 2: Heavy editorial header & footer rule + registration crosshairs
  noStroke();
  fill(0.090, 0.090, 0.094);
  rect(margin, margin * 0.45, innerW, 5.0);
  rect(margin, h - margin * 0.45 - 3.0, innerW * 0.62, 3.0);
  fill(0.831, 0.220, 0.133);
  rect(margin + innerW * 0.65, h - margin * 0.45 - 3.0, innerW * 0.35, 3.0);

  // Corner registration marks
  stroke(0.090, 0.090, 0.094, 0.75);
  strokeWeight(1.2);
  const corners = [
    [margin * 0.5, margin * 0.5],
    [w - margin * 0.5, margin * 0.5],
    [margin * 0.5, h - margin * 0.5],
    [w - margin * 0.5, h - margin * 0.5],
  ];
  for (let i = 0; i < 4; i++) {
    const cx = corners[i][0];
    const cy = corners[i][1];
    line(cx - 8, cy, cx + 8, cy);
    line(cx, cy - 8, cx, cy + 8);
  }
}