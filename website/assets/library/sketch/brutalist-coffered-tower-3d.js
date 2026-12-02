// Brutalist Coffered Tower 3D - Infinite Library (Sketch 3D)
param("tiers", 6, 4, 9);
param("ribDepth", 0.22, 0.10, 0.35);
param("orbit", 0.15, 0.0, 0.5);

function draw(t) {
  const nT = floor(tiers);
  scale(0.52);
  rotateY(0.65 + sin(t * orbit) * 0.30);
  rotateX(0.22);

  // Dark asphalt plaza plinth (#1A1C1F)
  push();
  translate(0, -1.72, 0);
  fill(0.102, 0.110, 0.122);
  box(3.4, 0.14, 3.4);
  pop();

  // Battered Brutalist Base Buttress (#8D867B)
  push();
  translate(0, -1.42, 0);
  fill(0.553, 0.525, 0.482);
  box(2.15, 0.46, 2.15);
  translate(0, 0.26, 0);
  fill(0.635, 0.604, 0.557);
  box(1.88, 0.18, 1.88);
  pop();

  // Recessed dark charcoal structural core (#181A1D)
  push();
  translate(0, 0.05, 0);
  fill(0.094, 0.102, 0.114);
  box(1.26, 2.65, 1.26);
  pop();

  // Stacked Precast Coffered Concrete Tiers (#B6AD9E)
  const tierH = 2.45 / nT;
  for (let i = 0; i < nT; i++) {
    const y = -1.05 + (i + 0.5) * tierH;
    // Horizontal spandrel slab
    push();
    translate(0, y - tierH * 0.38, 0);
    fill(0.714, 0.678, 0.620);
    box(1.68, 0.10, 1.68);
    pop();

    // Four monumental corner piers with deep vertical reveals
    for (let sx = -1; sx <= 1; sx += 2) {
      for (let sz = -1; sz <= 1; sz += 2) {
        push();
        translate(sx * 0.66, y, sz * 0.66);
        fill(0.745, 0.710, 0.651);
        box(0.42, tierH * 0.92, 0.42);
        pop();
      }
    }

    // Vertical acoustic baffle fins on all 4 facades
    const fins = 3;
    for (let f = 0; f < fins; f++) {
      const off = (f - 1) * 0.26;
      // Front & Back fins
      for (let sz = -1; sz <= 1; sz += 2) {
        push();
        translate(off, y, sz * (0.70 + ribDepth * 0.35));
        fill(0.659, 0.624, 0.569);
        box(0.08, tierH * 0.84, ribDepth);
        pop();
      }
      // Left & Right fins
      for (let sx = -1; sx <= 1; sx += 2) {
        push();
        translate(sx * (0.70 + ribDepth * 0.35), y, off);
        fill(0.612, 0.580, 0.525);
        box(ribDepth, tierH * 0.84, 0.08);
        pop();
      }
    }
  }

  // Crown parapet & twin skylight monitors
  push();
  translate(0, 1.44, 0);
  fill(0.765, 0.733, 0.678);
  box(1.76, 0.16, 1.76);
  for (let s = -1; s <= 1; s += 2) {
    push();
    translate(s * 0.45, 0.16, 0);
    fill(0.84, 0.82, 0.78);
    box(0.28, 0.18, 1.15);
    pop();
  }
  pop();
}