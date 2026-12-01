// Kanawa-Tsugi Joinery 3D - Infinite Library (Sketch 3D)
param("explode", 0.38, 0.0, 1.0);
param("orbit", 0.18, 0.0, 0.6);
param("scaleVal", 0.78, 0.45, 1.0);

function draw(t) {
  scale(scaleVal);
  rotateY(0.62 + sin(t * orbit) * 0.32);
  rotateX(0.34);

  const gap = 0.05 + explode * 0.42 * (0.5 + 0.5 * sin(t * 0.55));

  // Warm slate-charcoal workbench plinth with brass inlay border
  push();
  translate(0, -0.98, 0);
  fill(0.24, 0.25, 0.27);
  box(3.3, 0.14, 2.3);
  translate(0, 0.075, 0);
  fill(0.76, 0.62, 0.34);
  box(3.12, 0.02, 2.12);
  translate(0, 0.015, 0);
  fill(0.32, 0.33, 0.35);
  box(2.96, 0.02, 1.96);
  pop();

  // Left Hinoki Cedar Timber Beam (#D4B895) with laminated grain ribs
  push();
  translate(-gap * 0.5, 0.12, 0);
  fill(0.84, 0.73, 0.59);
  push();
  translate(-0.98, 0, 0);
  box(1.10, 0.54, 0.54);
  pop();
  fill(0.89, 0.79, 0.65);
  push();
  translate(-0.06, 0.16, 0);
  box(0.84, 0.22, 0.54);
  pop();
  fill(0.74, 0.62, 0.48);
  push();
  translate(-0.34, -0.14, 0);
  box(0.28, 0.28, 0.54);
  pop();
  // End-grain chamfer collar
  fill(0.62, 0.49, 0.35);
  push();
  translate(-1.53, 0, 0);
  box(0.05, 0.56, 0.56);
  pop();
  pop();

  // Right Hinoki Cedar Timber Beam (#C9AA83)
  push();
  translate(gap * 0.5, 0.12, 0);
  fill(0.79, 0.67, 0.52);
  push();
  translate(0.98, 0, 0);
  box(1.10, 0.54, 0.54);
  pop();
  fill(0.75, 0.63, 0.48);
  push();
  translate(0.06, -0.16, 0);
  box(0.84, 0.22, 0.54);
  pop();
  fill(0.86, 0.75, 0.61);
  push();
  translate(0.34, 0.14, 0);
  box(0.28, 0.28, 0.54);
  pop();
  fill(0.60, 0.47, 0.33);
  push();
  translate(1.53, 0, 0);
  box(0.05, 0.56, 0.56);
  pop();
  pop();

  // Perpendicular Cross-Mortise Tie Beam (Shiguchi intersection)
  for (let sz = -1; sz <= 1; sz += 2) {
    push();
    translate(0, -0.30, sz * (0.42 + gap * 0.35));
    fill(0.68, 0.55, 0.40);
    box(0.46, 0.28, 0.68);
    pop();
  }

  // Central Dark Walnut Shachisen Locking Wedge Key (#6E482E)
  push();
  translate(0, 0.12, gap * 0.78);
  fill(0.42, 0.26, 0.16);
  box(0.22, 0.20, 0.96);
  fill(0.82, 0.66, 0.36);
  translate(0, 0, 0.49);
  box(0.25, 0.23, 0.05);
  pop();

  // Twin vertical carpenter layout trestles with brass ferrules
  for (let s = -1; s <= 1; s += 2) {
    push();
    translate(s * 1.05, -0.56, 0);
    fill(0.18, 0.19, 0.20);
    box(0.18, 0.72, 0.88);
    translate(0, 0.37, 0);
    fill(0.78, 0.64, 0.35);
    box(0.20, 0.04, 0.90);
    pop();
  }
}