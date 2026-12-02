// Calder Kinetic Equilibrium 3D - Infinite Library (Sketch 3D)
param("tiers", 4, 2, 6);
param("sway", 0.32, 0.05, 0.8);
param("orbit", 0.18, 0.0, 0.6);

function draw(t) {
  const nT = floor(tiers);
  scale(0.58);
  rotateY(0.45 + sin(t * orbit) * 0.35);
  rotateX(0.18);

  // Gallery pedestal plinth at bottom
  push();
  translate(0, -1.65, 0);
  fill(0.86, 0.84, 0.80);
  box(2.4, 0.16, 2.4);
  pop();

  // Central suspension wire from ceiling
  push();
  translate(0, 1.35, 0);
  fill(0.14, 0.15, 0.16);
  cylinder(0.014, 1.0);
  pop();

  // Hierarchical cantilevered mobile arms
  let curY = 0.95;
  let curX = 0.0;
  let curZ = 0.0;
  const pal = [
    [0.722, 0.227, 0.176], // terracotta red
    [0.141, 0.290, 0.494], // cobalt blue
    [0.110, 0.118, 0.125], // matte obsidian
    [0.847, 0.678, 0.263], // brass ochre
  ];

  for (let i = 0; i < nT; i++) {
    const armLen = 2.1 * pow(0.76, i);
    const yaw = sin(t * (0.45 + i * 0.17) + i * 1.3) * sway * 1.4;
    const tilt = sin(t * 0.6 + i * 0.9) * 0.08;
    const c = pal[i % pal.length];

    push();
    translate(curX, curY, curZ);
    rotateY(yaw);
    rotateZ(tilt);

    // Horizontal curved-feel steel rod
    fill(0.16, 0.17, 0.19);
    push();
    rotateZ(HALF_PI);
    cylinder(0.018, armLen);
    pop();

    // Left counterweight disc/sphere
    push();
    translate(-armLen * 0.48, -0.14, 0);
    fill(0.16, 0.17, 0.19);
    cylinder(0.010, 0.28);
    translate(0, -0.16, 0);
    fill(c[0], c[1], c[2]);
    if (i % 2 === 0) {
      sphere(0.18 - i * 0.015);
    } else {
      box(0.38 - i * 0.04, 0.22, 0.035);
    }
    pop();

    // Right broad sail blade
    push();
    translate(armLen * 0.48, -0.18, 0);
    fill(0.16, 0.17, 0.19);
    cylinder(0.010, 0.36);
    translate(0, -0.22, 0);
    fill(0.11, 0.115, 0.125);
    box(0.52 - i * 0.05, 0.16, 0.03);
    pop();

    // Vertical drop wire to next tier
    if (i < nT - 1) {
      push();
      translate(armLen * 0.18, -0.24, 0);
      fill(0.16, 0.17, 0.19);
      cylinder(0.012, 0.48);
      pop();
    }
    pop();

    curY -= 0.48;
    curX += cos(yaw) * armLen * 0.18;
    curZ -= sin(yaw) * armLen * 0.18;
  }
}
