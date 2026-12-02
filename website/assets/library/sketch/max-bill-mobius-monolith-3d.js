// Max Bill Mobius Monolith 3D - Infinite Library (Sketch 3D)
param("segments", 72, 36, 120);
param("twist", 1.0, 0.5, 2.0);
param("orbit", 0.22, 0.0, 0.6);

function draw(t) {
  scale(0.68);
  rotateY(0.55 + t * orbit);
  rotateX(0.28);

  // Architectural limestone & graphite plinth
  push();
  translate(0, -1.32, 0);
  fill(0.84, 0.82, 0.78);
  box(2.8, 0.14, 2.8);
  translate(0, 0.11, 0);
  fill(0.16, 0.17, 0.20);
  box(2.2, 0.08, 2.2);
  pop();

  // Four stepped Concrete Art reference columns
  const cols = [
    [-0.92, -0.92, 0.75, [0.12, 0.28, 0.64]],
    [0.92, -0.92, 1.15, [0.85, 0.24, 0.16]],
    [-0.92, 0.92, 0.95, [0.88, 0.86, 0.82]],
    [0.92, 0.92, 0.55, [0.22, 0.24, 0.28]]
  ];
  for (let i = 0; i < 4; i++) {
    const c = cols[i];
    push();
    translate(c[0], -1.2 + c[2] * 0.5, c[1]);
    fill(c[3][0], c[3][1], c[3][2]);
    box(0.16, c[2], 0.16);
    pop();
  }

  // Continuous twisted Mobius ribbon
  const nSeg = floor(segments);
  const R = 1.02;
  for (let i = 0; i < nSeg; i++) {
    const u = (i / nSeg) * TAU;
    const halfTwist = u * 0.5 * twist + t * 0.15;
    push();
    rotateY(u);
    translate(R, 0.15 * sin(u * 2.0), 0);
    rotateZ(halfTwist);
    const shade = 0.78 + 0.18 * cos(u * 2.0);
    fill(shade * 0.96, shade * 0.95, shade * 0.92);
    box(0.46, 0.045, 0.13);
    // Crisp cobalt-blue edge rail
    translate(0.24, 0, 0);
    fill(0.12, 0.30, 0.68);
    box(0.035, 0.055, 0.135);
    pop();
  }
}