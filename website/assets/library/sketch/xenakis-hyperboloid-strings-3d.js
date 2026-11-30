// Xenakis Hyperboloid Strings 3D - Infinite Library (Sketch 3D)
param("strings", 36, 16, 60);
param("twist", 1.18, 0.4, 1.8);
param("orbit", 0.22, 0.0, 0.8);

function draw(t) {
  scale(0.54);
  rotateY(0.35 + t * orbit);
  rotateX(0.24);

  const R = 1.25;
  const H = 1.45;
  const nS = floor(strings);

  // Dark cast-iron upper & lower compression rings (#1E2026)
  fill(0.118, 0.125, 0.149);
  push();
  translate(0, H, 0);
  torus(R, 0.065);
  pop();

  push();
  translate(0, -H, 0);
  torus(R, 0.065);
  pop();

  // Base plinth ring
  push();
  translate(0, -H - 0.10, 0);
  fill(0.22, 0.20, 0.18);
  cylinder(R * 1.18, 0.09);
  pop();

  // Two flanking structural cast-iron columns
  fill(0.13, 0.14, 0.16);
  for (let s = -1; s <= 1; s += 2) {
    push();
    translate(s * (R + 0.14), 0, 0);
    cylinder(0.055, H * 2.08);
    pop();
  }

  // Doubly-ruled straight string families (+twist and -twist)
  const dx = R * cos(twist) - R;
  const dz = R * sin(twist);
  const dy = 2.0 * H;
  const chordLen = sqrt(dx * dx + dy * dy + dz * dz);
  const tiltZ = atan2(sqrt(dx * dx + dz * dz), dy);
  const yaw = atan2(dz, dx);

  for (let i = 0; i < nS; i++) {
    const a = (i / nS) * TAU;
    // Family A: +twist (warm linen-ivory #EAE4D3)
    push();
    rotateY(a);
    translate(R * 0.5 + R * 0.5 * cos(twist), 0, R * 0.5 * sin(twist));
    rotateY(-yaw);
    rotateZ(tiltZ);
    fill(0.918, 0.894, 0.827);
    cylinder(0.014, chordLen);
    pop();

    // Family B: -twist (burnished brass #C9A461)
    push();
    rotateY(a);
    translate(R * 0.5 + R * 0.5 * cos(-twist), 0, R * 0.5 * sin(-twist));
    rotateY(yaw);
    rotateZ(tiltZ);
    fill(0.788, 0.643, 0.380);
    cylinder(0.012, chordLen);
    pop();
  }
}