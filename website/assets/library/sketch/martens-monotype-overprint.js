// Martens Monotype Overprint - Infinite Library (Sketch 2D)
param("columns", 8, 4, 12);
param("layers", 4, 2, 6);
param("drift", 0.32, 0.0, 1.0);
param("inkAlpha", 0.76, 0.45, 0.95);

function draw(t) {
  // Unbleached archival cotton paper (#f2ede2)
  background(0.949, 0.929, 0.886);
  const w = width;
  const h = height;
  const margin = w * 0.09;
  const gw = w - margin * 2;
  const gh = h - margin * 2;
  const cols = floor(columns);
  const cw = gw / cols;

  // Translucent letterpress ink palette (vermilion, cobalt, ochre, graphite)
  const inks = [
    [0.867, 0.220, 0.133], // Vermilion
    [0.090, 0.282, 0.620], // Cobalt
    [0.910, 0.659, 0.141], // Ochre
    [0.125, 0.133, 0.153]  // Graphite
  ];

  // Subtle typographic baseline hairlines
  stroke(0.78, 0.75, 0.69, 0.55);
  strokeWeight(1.0);
  for (let r = 0; r <= 16; r++) {
    const y = margin + (r / 16) * gh;
    line(margin, y, w - margin, y);
  }

  // Overprinted modular letterpress blocks & punched circles
  noStroke();
  const nLayers = floor(layers);
  for (let l = 0; l < nLayers; l++) {
    const ink = inks[l % inks.length];
    const phase = t * 0.35 * drift + l * 1.15;
    for (let c = 0; c < cols; c++) {
      const seed = sin(c * 12.9898 + l * 78.233) * 43758.5453;
      const frac = seed - floor(seed);
      if (frac < 0.28) continue;

      const x = margin + c * cw + cw * 0.08;
      const bw = cw * 0.84;
      const bh = gh * (0.14 + 0.36 * frac);
      const yOff = ((l * 0.21 + frac * 0.5 + 0.06 * sin(phase + c)) % 0.72) * gh;
      const y = margin + yOff;

      fill(ink[0], ink[1], ink[2], inkAlpha * 0.85);
      rect(x, y, bw, min(bh, h - margin - y));

      // Punched circular aperture / counter-form on alternating cells
      if ((c + l) % 2 === 0) {
        const cx = x + bw * 0.5;
        const cy = y + min(bh, h - margin - y) * 0.5;
        const rad = bw * (0.28 + 0.12 * cos(phase + c * 0.7));
        fill(0.949, 0.929, 0.886, 0.88);
        circle(cx, cy, rad);
        fill(ink[0], ink[1], ink[2], inkAlpha * 0.55);
        circle(cx + rad * 0.25, cy, rad * 0.52);
      }
    }
  }

  // Crisp letterpress registration & colophon bars
  stroke(0.125, 0.133, 0.153, 0.85);
  strokeWeight(1.5);
  const cm = 14;
  line(margin - cm, margin, margin - 4, margin);
  line(margin, margin - cm, margin, margin - 4);
  line(w - margin + 4, h - margin, w - margin + cm, h - margin);
  line(w - margin, h - margin + 4, w - margin, h - margin + cm);

  noStroke();
  for (let i = 0; i < 4; i++) {
    fill(inks[i][0], inks[i][1], inks[i][2], 0.95);
    rect(margin + i * 26, h - margin * 0.55, 20, 8);
  }
}