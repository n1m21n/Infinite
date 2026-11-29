// Mezzotint Rocker Etching - Infinite Library (Sketch 2D)
param("rocker_density", 46, 28, 72);
param("burnish", 0.58, 0.25, 0.95);
param("plate_tone", 0.16, 0.05, 0.35);
param("drift", 0.18, 0.0, 0.8);

function hash2(ix, iy) {
  let n = sin(ix * 127.1 + iy * 311.7) * 43758.5453;
  return n - floor(n);
}

function draw(t) {
  background(0.839, 0.761, 0.639);
  const w = width;
  const h = height;
  const margin = w * 0.085;
  const pw = w - margin * 2;
  const ph = h - margin * 2;

  noStroke();
  fill(0.24, 0.19, 0.14, 0.35);
  rect(margin + 5, margin + 6, pw, ph);

  fill(0.071 + plate_tone * 0.12, 0.063 + plate_tone * 0.10, 0.055 + plate_tone * 0.08);
  rect(margin, margin, pw, ph);

  const cols = floor(rocker_density);
  const rows = floor(rocker_density);
  const cw = pw / cols;
  const ch = ph / rows;
  const phase = t * drift;

  const cx1 = 0.44 + 0.04 * sin(phase);
  const cy1 = 0.46 + 0.03 * cos(phase * 0.8);
  const cx2 = 0.66 - 0.03 * cos(phase * 0.6);
  const cy2 = 0.58 + 0.03 * sin(phase * 0.7);

  for (let r = 0; r < rows; r++) {
    for (let c = 0; c < cols; c++) {
      const u = (c + 0.5) / cols;
      const v = (r + 0.5) / rows;
      const x = margin + (c + 0.5) * cw;
      const y = margin + (r + 0.5) * ch;

      const d1 = sqrt(pow((u - cx1) * 1.15, 2) + pow((v - cy1) * 0.85, 2));
      const d2 = sqrt(pow((u - cx2) * 0.9, 2) + pow((v - cy2) * 1.25, 2));
      const dome = max(exp(-d1 * d1 * 9.5), 0.75 * exp(-d2 * d2 * 12.0));
      const light = min(1.0, max(0.0, dome * burnish * 1.35));

      const jit = hash2(c, r);
      const ang = (jit - 0.5) * 0.6 + (c % 2 === 0 ? 0.52 : -0.52);

      if (light > 0.12) {
        const rad = cw * (0.22 + 0.48 * light);
        noStroke();
        fill(0.839, 0.761, 0.639, 0.18 + 0.72 * light);
        ellipse(x + (jit - 0.5) * cw * 0.35, y + (hash2(r, c) - 0.5) * ch * 0.35, rad, rad * 0.85);
      }

      if (light < 0.78) {
        const strokeAlpha = (1.0 - light) * 0.75;
        stroke(0.549, 0.447, 0.345, strokeAlpha * 0.65);
        strokeWeight(1.1);
        const len = cw * (0.42 + 0.35 * jit);
        const dx = cos(ang) * len * 0.5;
        const dy = sin(ang) * len * 0.5;
        line(x - dx, y - dy, x + dx, y + dy);
      }
    }
  }

  noFill();
  stroke(0.839, 0.761, 0.639, 0.52);
  strokeWeight(1.4);
  for (let k = 0; k < 5; k++) {
    const rad = pw * (0.14 + k * 0.065);
    ellipse(margin + pw * cx1, margin + ph * cy1, rad * 1.65, rad * 1.28);
  }

  stroke(0.16, 0.13, 0.10, 0.88);
  strokeWeight(2.2);
  rect(margin, margin, pw, ph);
  stroke(0.839, 0.761, 0.639, 0.45);
  strokeWeight(1.0);
  rect(margin + 6, margin + 6, pw - 12, ph - 12);
}
