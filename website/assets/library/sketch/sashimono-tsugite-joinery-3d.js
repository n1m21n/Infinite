// Sashimono Tsugite Joinery 3D - Infinite Library (Sketch 3D)
param("joints", 3, 2, 5);
param("breathe", 0.22, 0.0, 0.5);
param("spin", 0.25, 0.0, 0.8);

function draw(t) {
  const n = Math.floor(joints);
  const gap = (0.5 + 0.5 * sin(t * 1.1)) * breathe * 0.24;

  push();
  rotateX(0.48 + 0.08 * sin(t * 0.4));
  rotateY(0.68 + t * spin * 0.35);

  // Charred yakisugi architectural plinth frame
  for (let i = -1; i <= 1; i += 2) {
    push();
    translate(0, -0.92, i * 0.95);
    fill(0.11, 0.09, 0.08);
    box(2.35, 0.06, 0.08);
    pop();
    push();
    translate(i * 1.14, -0.92, 0);
    fill(0.11, 0.09, 0.08);
    box(0.08, 0.06, 1.98);
    pop();
  }

  // Interlocking Kanawa-tsugi stepped scarf beams
  for (let j = 0; j < n; j++) {
    const oy = (j - (n - 1) * 0.5) * 0.52;
    const rot = (j % 2 === 0) ? 0.0 : 1.5708;

    push();
    translate(0, oy, 0);
    rotateY(rot);

    // Left honey-hinoki beam with stepped mortise tongues
    push();
    translate(-0.48 - gap, 0, 0);
    fill(0.85, 0.61, 0.38);
    box(0.95, 0.24, 0.24);
    translate(0.56, 0.06, 0);
    fill(0.76, 0.52, 0.30);
    box(0.32, 0.12, 0.24);
    translate(0.14, -0.12, 0);
    fill(0.68, 0.45, 0.24);
    box(0.22, 0.12, 0.16);
    pop();

    // Right warm-cedar beam interlocking opposite
    push();
    translate(0.48 + gap, 0, 0);
    fill(0.74, 0.48, 0.26);
    box(0.95, 0.24, 0.24);
    translate(-0.56, -0.06, 0);
    fill(0.66, 0.41, 0.21);
    box(0.32, 0.12, 0.24);
    translate(-0.14, 0.12, 0);
    fill(0.88, 0.66, 0.43);
    box(0.22, 0.12, 0.16);
    pop();

    // Vertical locking wedge key (shachi-sen) in dark walnut
    push();
    translate(0, gap * 0.5, 0);
    fill(0.22, 0.13, 0.08);
    box(0.11, 0.36, 0.28);
    pop();

    // Draw-bore dowel pegs
    for (let p = -1; p <= 1; p += 2) {
      push();
      translate(p * 0.58, 0, 0.13);
      fill(0.28, 0.17, 0.10);
      box(0.045, 0.045, 0.04);
      pop();
    }
    pop();
  }

  // Vertical corner posts framing the joinery assembly
  for (let px = -1; px <= 1; px += 2) {
    for (let pz = -1; pz <= 1; pz += 2) {
      push();
      translate(px * 0.92, -0.05, pz * 0.78);
      fill(0.44, 0.26, 0.14);
      box(0.10, 1.72, 0.10);
      pop();
    }
  }
  pop();
}
