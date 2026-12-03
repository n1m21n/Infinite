// Lissitzky Proun Axonometry - Infinite Library (Sketch 2D)
param("tilt", 0.34, 0.15, 0.55);
param("tension", 0.72, 0.3, 1.0);
param("drift", 0.35, 0.0, 1.0);
param("grain", 0.55, 0.0, 1.0);

function draw(t) {
  // Archival rag paper ground (#F2ECE0)
  background(0.949, 0.925, 0.878);
  const w = width;
  const h = height;
  const cx = w * 0.5;
  const cy = h * 0.5;

  // Outer archival mat border & hairline drafting frame
  const pad = w * 0.075;
  noFill();
  stroke(0.110, 0.114, 0.122, 0.78);
  strokeWeight(2.0);
  rect(pad, pad, w - pad * 2, h - pad * 2);

  stroke(0.55, 0.48, 0.38, 0.35);
  strokeWeight(1.0);
  rect(pad + 12, pad + 12, w - (pad + 12) * 2, h - (pad + 12) * 2);

  // Subtle orthogonal drafting grid
  stroke(0.110, 0.114, 0.122, 0.08);
  strokeWeight(1.0);
  for (let i = 1; i < 8; i++) {
    const gx = pad + (w - pad * 2) * (i / 8);
    const gy = pad + (h - pad * 2) * (i / 8);
    line(gx, pad, gx, h - pad);
    line(pad, gy, w - pad, gy);
  }

  const sway = sin(t * 0.75) * 0.03 * drift;
  const ang = -tilt + sway;

  // Cerulean axonometric slab (#4D8BC6)
  push();
  translate(cx - w * 0.02, cy - h * 0.06);
  rotate(ang * 0.45);
  noStroke();
  fill(0.302, 0.545, 0.776, 0.94);
  rect(-w * 0.14, -h * 0.16, w * 0.28, h * 0.28);
  // Shadowed side bevel
  fill(0.16, 0.32, 0.50, 0.9);
  quad(-w * 0.14, h * 0.12, w * 0.14, h * 0.12, w * 0.17, h * 0.155, -w * 0.11, h * 0.155);
  pop();

  // Carbon black flywheel disc (#1C1D1F)
  const discX = cx - w * 0.13;
  const discY = cy + h * 0.11;
  const discR = w * 0.125;
  noStroke();
  fill(0.110, 0.114, 0.122);
  circle(discX, discY, discR * 2.0);
  // Inner drafting crosshairs on disc
  stroke(0.949, 0.925, 0.878, 0.42);
  strokeWeight(1.2);
  line(discX - discR * 0.55, discY, discX + discR * 0.55, discY);
  line(discX, discY - discR * 0.55, discX, discY + discR * 0.55);

  // Cantilevered vermilion beam (#E1251B)
  push();
  translate(cx - w * 0.04, cy + h * 0.01);
  rotate(ang);
  noStroke();
  fill(0.882, 0.145, 0.106);
  rect(-w * 0.34, -h * 0.032, w * 0.56 * tension + w * 0.10, h * 0.064);
  // Vermilion wedge accent at lower right
  fill(0.882, 0.145, 0.106, 0.92);
  triangle(w * 0.16, h * 0.15, w * 0.34, h * 0.08, w * 0.22, h * 0.24);
  pop();

  // Ochre counterweight bar (#D9AF3D) & warm timber strut
  push();
  translate(discX + w * 0.02, discY + h * 0.01);
  rotate(ang * 0.2 - 0.12);
  noStroke();
  fill(0.851, 0.686, 0.239);
  rect(-w * 0.08, -h * 0.022, w * 0.14, h * 0.044);
  fill(0.76, 0.75, 0.72);
  rect(-w * 0.04, h * 0.022, w * 0.15, h * 0.024);
  pop();

  // Crisp long carbon tension needle & secondary cross-beam
  push();
  translate(cx + w * 0.05, cy - h * 0.04);
  rotate(ang * 0.85);
  noStroke();
  fill(0.110, 0.114, 0.122);
  rect(-w * 0.15, -h * 0.007, w * 0.52, h * 0.014);
  // Diagonal ochre timber cross-strut
  rotate(0.78);
  fill(0.82, 0.72, 0.50, 0.92);
  stroke(0.110, 0.114, 0.122, 0.75);
  strokeWeight(1.2);
  rect(w * 0.06, -h * 0.16, w * 0.026, h * 0.24);
  pop();

  // Fine archival registration ticks & stamped block
  stroke(0.110, 0.114, 0.122, 0.65);
  strokeWeight(1.4);
  for (let k = 0; k < 12; k++) {
    const tx = pad + 26 + k * 14;
    line(tx, h - pad - 24, tx, h - pad - (k % 4 === 0 ? 10 : 16));
  }
  noFill();
  stroke(0.882, 0.145, 0.106, 0.72);
  strokeWeight(1.5);
  rect(pad + 26, h - pad - 54, 96, 22);

  // Subtle paper grain specks
  if (grain > 0.05) {
    noStroke();
    const nDots = floor(140 * grain);
    for (let i = 0; i < nDots; i++) {
      const rx = ((i * 7919) % 997) / 997.0;
      const ry = ((i * 6271) % 991) / 991.0;
      fill(0.25, 0.22, 0.18, 0.08 * grain);
      circle(pad + rx * (w - pad * 2), pad + ry * (h - pad * 2), 2.2);
    }
  }
}