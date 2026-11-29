// Chernikhov Axonometric Truss - Infinite Library (Sketch 2D)
param("bays", 7, 4, 12);
param("cantilever", 0.62, 0.3, 1.0);
param("angle", 0.46, 0.2, 0.85);
param("grain", 520, 100, 1000);

function draw(t) {
  // Architectural drafting vellum (#EDE9DF)
  background(0.929, 0.914, 0.875);
  const w = width;
  const h = height;
  const cx = w * 0.5;
  const cy = h * 0.52;

  // Fine blueprint-vellum drafting grid
  stroke(0.32, 0.34, 0.38, 0.18);
  strokeWeight(0.9);
  const step = w / 16;
  for (let i = 1; i < 16; i++) {
    line(i * step, h * 0.04, i * step, h * 0.96);
    line(w * 0.04, i * step, w * 0.96, i * step);
  }

  noStroke();
  for (let i = 0; i < grain; i++) {
    const gx = ((i * 0.7548776662) % 1.0) * w;
    const gy = ((i * 0.5698402910) % 1.0) * h;
    fill(0.25, 0.24, 0.22, 0.10);
    circle(gx, gy, 1.3);
  }

  // Heavy graphite base plinth & vertical tower spine (#1C1E22)
  fill(0.110, 0.118, 0.133);
  rect(w * 0.14, h * 0.78, w * 0.72, h * 0.065);
  rect(w * 0.26, h * 0.16, w * 0.075, h * 0.62);

  // Cadmium ochre cantilevered mass (#D98B16)
  fill(0.851, 0.545, 0.086);
  rect(w * 0.22, h * 0.44, w * 0.44 * cantilever + w * 0.18, h * 0.085);

  // Diagonal Constructivist girder with open truss bays
  push();
  translate(cx - w * 0.05, cy - h * 0.05);
  rotate(-angle + 0.04 * sin(t * 0.35));
  const span = w * 0.68;
  const th = h * 0.13;
  fill(0.110, 0.118, 0.133);
  rect(-span * 0.5, -th * 0.5, span, th * 0.18);
  rect(-span * 0.5, th * 0.32, span, th * 0.18);

  stroke(0.110, 0.118, 0.133);
  strokeWeight(3.2);
  const n = floor(bays);
  const bw = span / n;
  for (let i = 0; i < n; i++) {
    const x0 = -span * 0.5 + i * bw;
    const x1 = x0 + bw;
    line(x0, -th * 0.4, x1, th * 0.4);
    line(x0, th * 0.4, x1, -th * 0.4);
    line(x0, -th * 0.4, x0, th * 0.4);
  }
  noStroke();
  pop();

  // Vermilion counterweight discs & tension rod (#D62D20)
  fill(0.839, 0.176, 0.125);
  circle(w * 0.72, h * 0.26, w * 0.13);
  fill(0.929, 0.914, 0.875);
  circle(w * 0.72, h * 0.26, w * 0.05);

  fill(0.839, 0.176, 0.125);
  rect(w * 0.48, h * 0.13, w * 0.018, h * 0.66);

  // Steel-blue secondary crane arm (#224477)
  push();
  translate(w * 0.52, h * 0.32);
  rotate(0.28 - 0.03 * cos(t * 0.4));
  fill(0.133, 0.267, 0.467);
  rect(-w * 0.18, -h * 0.022, w * 0.46, h * 0.044);
  pop();

  // Fine technical dimension ticks
  stroke(0.839, 0.176, 0.125, 0.8);
  strokeWeight(1.5);
  line(w * 0.14, h * 0.88, w * 0.86, h * 0.88);
  for (let k = 0; k <= 8; k++) {
    const tx = w * 0.14 + (w * 0.72 * k) / 8;
    line(tx, h * 0.868, tx, h * 0.892);
  }
}