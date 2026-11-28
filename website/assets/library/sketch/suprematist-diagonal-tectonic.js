// Suprematist Diagonal Tectonic - Infinite Library (Sketch 2D)
param("tilt", 0.56, 0.2, 1.1);
param("tension", 1.0, 0.4, 1.8);
param("grain", 650, 150, 1200);
param("drift", 0.15, 0.0, 0.6);

function draw(t) {
  // Warm chalky gesso canvas (#F1EFE9)
  background(0.945, 0.937, 0.914);
  const w = width;
  const h = height;
  const cx = w * 0.5;
  const cy = h * 0.5;
  const ph = t * drift;

  // Fine graphite drafting axes & subtle gesso stipple
  stroke(0.22, 0.21, 0.20, 0.16);
  strokeWeight(1.0);
  for (let i = 1; i <= 6; i++) {
    const x = (w * i) / 7;
    line(x, h * 0.06, x, h * 0.94);
    const y = (h * i) / 7;
    line(w * 0.06, y, w * 0.94, y);
  }
  noStroke();
  for (let i = 0; i < grain; i++) {
    const gx = ((i * 0.6180339887) % 1.0) * w;
    const gy = ((i * 0.3819660113 + sin(i * 11.3) * 0.02) % 1.0) * h;
    fill(0.45, 0.43, 0.39, 0.11);
    circle(gx, gy, 1.5);
  }

  // Horizontal aubergine anchor beam (#3B213E)
  push();
  translate(cx * 0.98, cy + h * 0.06);
  rotate(0.015 * sin(ph));
  fill(0.231, 0.129, 0.243);
  rect(-w * 0.33, -h * 0.045, w * 0.66, h * 0.09);
  pop();

  // Primary rotated ultramarine tectonic square (#162F78)
  push();
  translate(cx + w * 0.09, cy - h * 0.03);
  rotate(-tilt + 0.04 * sin(ph * 0.8));
  fill(0.086, 0.184, 0.471);
  rect(-w * 0.145, -w * 0.145, w * 0.29, w * 0.29);
  pop();

  // Emerald green diagonal girder (#0F7D4A)
  push();
  translate(cx - w * 0.16, cy - h * 0.16);
  rotate(-tilt + 0.06);
  fill(0.059, 0.490, 0.290);
  rect(-w * 0.052, -h * 0.18, w * 0.104, h * 0.36);
  pop();

  // Vermilion piercing needle & counterweight blocks (#DF2C22)
  push();
  translate(cx + w * 0.03, cy - h * 0.05);
  rotate(-tilt - 0.04);
  fill(0.875, 0.173, 0.133);
  rect(-w * 0.008, -h * 0.27 * tension, w * 0.016, h * 0.54 * tension);
  pop();

  // Carbon black flank bars (#141517)
  push();
  translate(cx - w * 0.28, cy - h * 0.24);
  rotate(-tilt + 0.05);
  fill(0.078, 0.082, 0.090);
  rect(-w * 0.022, -h * 0.12, w * 0.044, h * 0.24);
  rect(w * 0.045, -h * 0.17, w * 0.032, h * 0.09);
  pop();

  // Cadmium ochre harmonic cluster (#E6A214)
  push();
  translate(cx + w * 0.22, cy - h * 0.21);
  rotate(-tilt + 0.02);
  fill(0.902, 0.635, 0.078);
  rect(-w * 0.022, -h * 0.11, w * 0.044, h * 0.22);
  rect(w * 0.038, -h * 0.06, w * 0.036, h * 0.12);
  rect(-w * 0.065, h * 0.01, w * 0.028, h * 0.06);
  pop();

  // Lower vermilion & ochre dynamic counterpoint cluster
  push();
  translate(cx - w * 0.12, cy + h * 0.27);
  rotate(-tilt + 0.03);
  fill(0.875, 0.173, 0.133);
  rect(-w * 0.14, -h * 0.08, w * 0.06, h * 0.14);
  fill(0.902, 0.635, 0.078);
  rect(w * 0.04, -h * 0.09, w * 0.045, h * 0.22);
  fill(0.078, 0.082, 0.090);
  rect(-w * 0.02, -h * 0.05, w * 0.045, h * 0.16);
  pop();

  // Crisp drafting corner registration marks
  stroke(0.078, 0.082, 0.090, 0.65);
  strokeWeight(1.5);
  const m = w * 0.05;
  line(m, m, m + 22, m); line(m, m, m, m + 22);
  line(w - m, h - m, w - m - 22, h - m); line(w - m, h - m, w - m, h - m - 22);
}