// Candela Hypar Cascaron 3D - Infinite Library (Sketch 3D)
param("lobes", 8, 5, 12);
param("archLift", 1.15, 0.6, 1.7);
param("orbit", 0.16, 0.0, 0.6);

function draw(t) {
  const nL = floor(lobes);
  scale(0.56);
  rotateY(0.45 + sin(t * orbit) * 0.28);
  rotateX(0.32);

  // Terracotta-ochre plaza plinth (#A46352)
  push();
  translate(0, -1.05, 0);
  fill(0.643, 0.388, 0.322);
  cylinder(2.25, 0.14);
  pop();

  // Dark charcoal interior shadow core
  push();
  translate(0, -0.58, 0);
  fill(0.110, 0.129, 0.149);
  cylinder(1.32, 0.76);
  pop();

  // Eight intersecting hyperbolic paraboloid (hypar) concrete shell lobes
  const ribs = 14;
  for (let l = 0; l < nL; l++) {
    const baseA = (l / nL) * TAU;
    push();
    rotateY(baseA);

    for (let r = 0; r < ribs; r++) {
      const u = r / max(1, ribs - 1);
      const rad = 0.22 + u * 1.65;
      // Hypar ruled profile: rises steeply toward cantilevered outer gable
      const yPos = -0.82 + pow(u, 1.45) * archLift;
      const spanW = 0.18 + u * 1.12;
      const tilt = 0.34 - u * 0.48;

      push();
      translate(rad, yPos, 0);
      rotateZ(tilt);
      // Chalky limestone concrete shell (#E5E2DA) alternating with formwork shadow (#9BA3AB)
      if (r % 2 === 0) {
        fill(0.898, 0.886, 0.855);
      } else {
        fill(0.76, 0.77, 0.79);
      }
      box(0.15, 0.075, spanW);
      pop();
    }

    // Sharp parabolic edge ridge beam
    push();
    translate(1.88, -0.82 + archLift * 0.96, 0);
    rotateZ(-0.22);
    fill(0.94, 0.92, 0.88);
    box(0.09, 0.11, 1.28);
    pop();

    pop();
  }

  // Central compression ring oculus
  push();
  translate(0, -0.78, 0);
  fill(0.898, 0.886, 0.855);
  torus(0.28, 0.06);
  pop();
}
