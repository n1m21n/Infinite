// Kumiko Cedar Pavilion 3D - Infinite Library (Sketch 3D)
param("bays", 5, 3, 7);
param("tiers", 3, 2, 5);
param("orbit", 0.16, 0.0, 0.6);

function draw(t) {
  const nB = floor(bays);
  const nT = floor(tiers);
  scale(0.56);
  rotateY(0.58 + sin(t * orbit) * 0.25);
  rotateX(0.32);

  // Dark slate stone plinth (#2B241E)
  push();
  translate(0, -1.18, 0);
  fill(0.169, 0.141, 0.118);
  box(3.8, 0.18, 3.8);
  pop();

  // Warm hinoki cypress perimeter deck
  push();
  translate(0, -1.04, 0);
  fill(0.839, 0.710, 0.533);
  box(3.4, 0.10, 3.4);
  pop();

  const span = 2.8;
  const step = span / nB;

  // Vertical cedar corner & bay posts
  for (let i = 0; i <= nB; i++) {
    for (let j = 0; j <= nB; j++) {
      if (i === 0 || i === nB || j === 0 || j === nB) {
        const px = -span * 0.5 + i * step;
        const pz = -span * 0.5 + j * step;
        push();
        translate(px, 0.0, pz);
        fill(0.52, 0.36, 0.22); // toasted cedar
        box(0.075, 2.0, 0.075);
        pop();
      }
    }
  }

  // Layered Kumiko latticework screens on all 4 facades + roof canopy
  for (let tier = 0; tier < nT; tier++) {
    const ty = -0.75 + tier * (1.55 / max(1, nT - 1));
    // Horizontal shoji transoms
    for (let s = 0; s < 4; s++) {
      push();
      rotateY(s * HALF_PI);
      translate(0, ty, span * 0.5);
      fill(0.85, 0.73, 0.55);
      box(span + 0.08, 0.055, 0.055);

      // Diagonal asanoha (hemp-leaf) infill struts per bay
      for (let b = 0; b < nB; b++) {
        const bx = -span * 0.5 + (b + 0.5) * step;
        push();
        translate(bx, 0.22, 0);
        rotateZ(0.785);
        fill(0.92, 0.84, 0.70);
        box(step * 0.72, 0.03, 0.03);
        pop();

        push();
        translate(bx, 0.22, 0);
        rotateZ(-0.785);
        fill(0.76, 0.59, 0.40);
        box(step * 0.72, 0.03, 0.03);
        pop();
      }
      pop();
    }
  }

  // Cantilevered Kumiko coffered roof grid
  push();
  translate(0, 1.05, 0);
  for (let i = 0; i <= nB; i++) {
    const pos = -span * 0.5 + i * step;
    push();
    translate(pos, 0, 0);
    fill(0.86, 0.74, 0.56);
    box(0.06, 0.10, span + 0.55);
    pop();

    push();
    translate(0, 0.04, pos);
    fill(0.62, 0.44, 0.28);
    box(span + 0.55, 0.08, 0.06);
    pop();
  }
  pop();

  // Inner warm lantern core
  push();
  translate(0, -0.15, 0);
  fill(0.96, 0.92, 0.84);
  box(0.62, 0.92, 0.62);
  pop();
}
