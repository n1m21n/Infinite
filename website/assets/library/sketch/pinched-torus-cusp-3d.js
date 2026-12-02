// Pinched Torus Cusp 3D - Infinite Library (Sketch 3D)
param("uSteps", 28, 16, 42);
param("vSteps", 16, 8, 24);
param("pinch", 0.92, 0.4, 1.0);
param("orbit", 0.22, 0.0, 0.8);

function draw(t) {
  const nu = floor(uSteps);
  const nv = floor(vSteps);
  scale(0.62);
  rotateY(0.45 + t * orbit);
  rotateX(0.42 + 0.12 * sin(t * 0.3));

  const R = 1.25;
  const rBase = 0.58;

  // Architectural dark slate pedestal ring
  push();
  translate(0, -1.05, 0);
  fill(0.14, 0.15, 0.19);
  cylinder(1.55, 0.12, 32);
  pop();

  // Pinched torus: minor radius shrinks to (1 - pinch) at u = PI
  for (let i = 0; i < nu; i++) {
    const u = (i / nu) * TAU;
    const uNext = ((i + 1) / nu) * TAU;
    const uMid = 0.5 * (u + uNext);

    const pinchFactor = max(0.06, 1.0 - pinch * (0.5 - 0.5 * cos(uMid)));
    const rTube = rBase * pinchFactor;

    const cx = R * cos(uMid);
    const cz = R * sin(uMid);

    // Spectral topological shading from violet -> teal -> copper
    const hue = 0.72 - 0.58 * (0.5 + 0.5 * cos(uMid));
    const sat = 0.52;
    const lit = 0.46 + 0.18 * pinchFactor;

    for (let j = 0; j < nv; j++) {
      const v = (j / nv) * TAU;
      const px = (R + rTube * cos(v)) * cos(uMid);
      const py = rTube * sin(v);
      const pz = (R + rTube * cos(v)) * sin(uMid);

      push();
      translate(px, py, pz);
      rotateY(-uMid);
      rotateZ(v);
      fill(hsl(hue, sat, lit));
      box(0.14 + 0.12 * pinchFactor, 0.09 + 0.08 * pinchFactor, 0.18 + 0.14 * pinchFactor);
      pop();
    }

    // Structural meridian rib
    push();
    translate(cx, 0, cz);
    rotateY(-uMid);
    fill(0.88, 0.85, 0.80);
    torus(rTube + 0.02, 0.018, 12, 6);
    pop();
  }
}
