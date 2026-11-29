// Alvorada Parabolic Colonnade 3D - Infinite Library (Sketch 3D)
param("arches", 5, 3, 7);
param("louver_count", 28, 12, 42);
param("arch_span", 0.68, 0.45, 0.9);

function draw(t) {
  push();
  rotateY(0.28 + 0.1 * sin(t * 0.22));
  rotateX(0.12);

  // Dark slate reflecting basin
  push();
  translate(0, -0.92, 0.2);
  fill(0.13, 0.24, 0.27);
  box(3.8, 0.08, 2.2);
  pop();

  // Horizontal marble podium slab
  push();
  translate(0, -0.68, 0.0);
  fill(0.89, 0.87, 0.83);
  box(3.4, 0.10, 1.15);
  pop();

  // Recessed turquoise-tinted glass curtain & vertical brise louvers
  const nL = floor(louver_count);
  push();
  translate(0, 0.05, -0.34);
  fill(0.32, 0.56, 0.56);
  box(3.15, 1.32, 0.06);
  pop();

  for (let i = 0; i < nL; i++) {
    const lx = -1.52 + (i / (nL - 1)) * 3.04;
    push();
    translate(lx, 0.05, -0.26);
    rotateY(0.35);
    fill(0.68, 0.82, 0.80);
    box(0.03, 1.30, 0.09);
    pop();
  }

  // Sculpted Niemeyer parabolic arch colonnade piers
  const nA = floor(arches);
  const totalW = nA * arch_span;
  for (let a = 0; a <= nA; a++) {
    const px = -totalW * 0.5 + a * arch_span;
    const steps = 10;
    for (let s = 0; s < steps; s++) {
      const u = s / (steps - 1);
      const y = -0.60 + u * 1.38;
      // Tapered concave silhouette
      const wTop = 0.08 + 0.34 * pow(1.0 - u, 2.2);
      push();
      translate(px, y, 0.32);
      fill(0.93, 0.92, 0.89);
      box(wTop, 0.16, 0.16);
      pop();
    }
  }

  // Upper floating roof fascia
  push();
  translate(0, 0.80, 0.02);
  fill(0.94, 0.93, 0.90);
  box(totalW + 0.35, 0.11, 1.05);
  pop();
  pop();
}