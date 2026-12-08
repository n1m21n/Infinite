// Prouve Folded Portal 3D - Infinite Library (Sketch 3D)
param("bays", 7, 4, 10);
param("pitch", 0.52, 0.25, 0.85);
param("spin", 0.16, 0.0, 0.5);

function draw(t) {
  rotateX(pitch);
  rotateZ(t * spin + 0.58);

  // Dark asphalt & concrete plinth
  push();
  translate(0, 0, -0.74);
  fill(0.16, 0.18, 0.21);
  box(2.9, 2.2, 0.08);
  pop();

  const nBays = Math.floor(bays);
  const spanX = 2.2;

  // Rhythmic folded sheet-steel portal frames
  for (let i = 0; i < nBays; i++) {
    const u = nBays > 1 ? i / (nBays - 1) - 0.5 : 0;
    const x = u * spanX;

    // Front and rear tapered steel mullions
    for (let side = -1; side <= 1; side += 2) {
      push();
      translate(x, side * 0.72, -0.10);
      rotateX(side * -0.09);
      fill(0.56, 0.61, 0.65);
      box(0.055, 0.11, 1.22);
      pop();

      // Cantilevered canopy fin
      push();
      translate(x, side * 0.92, -0.35);
      rotateX(side * 0.18);
      fill(0.38, 0.43, 0.47);
      box(0.04, 0.34, 0.045);
      pop();
    }

    // Folded roof portal beam
    push();
    translate(x, 0, 0.48);
    fill(0.84, 0.87, 0.90);
    box(0.06, 1.48, 0.08);
    pop();

    // Sawtooth clerestory truss ridge
    push();
    translate(x, -0.14, 0.66);
    rotateX(0.52);
    fill(0.75, 0.79, 0.83);
    box(0.045, 0.55, 0.055);
    pop();

    push();
    translate(x, 0.22, 0.66);
    rotateX(-0.52);
    fill(0.65, 0.70, 0.75);
    box(0.045, 0.55, 0.055);
    pop();
  }

  // Longitudinal terracotta-oxide spandrel beams (#A6523E)
  for (let side = -1; side <= 1; side += 2) {
    push();
    translate(0, side * 0.72, 0.42);
    fill(0.651, 0.322, 0.243);
    box(spanX + 0.22, 0.06, 0.09);
    pop();
  }

  // Ridge purlin & skylight spine
  push();
  translate(0, 0.04, 0.82);
  fill(0.88, 0.90, 0.92);
  box(spanX + 0.18, 0.07, 0.07);
  pop();
}