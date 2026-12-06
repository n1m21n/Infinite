// Albi Pipe Organ Ranks 3D - Infinite Library (Sketch 3D)
param("pipes", 21, 11, 31);
param("swell", 0.12, 0.0, 0.35);
param("spin", 0.15, 0.0, 0.5);

function draw(t) {
  rotateX(0.72);
  rotateZ(t * spin + 0.35);

  // Dark carved oak windchest base & plinth
  push();
  translate(0, 0, -0.72);
  fill(0.22, 0.15, 0.10);
  box(2.35, 0.62, 0.24);
  pop();

  push();
  translate(0, 0, -0.56);
  fill(0.32, 0.22, 0.14);
  box(2.15, 0.52, 0.10);
  pop();

  // Side oak tower pilasters
  for (let s = -1; s <= 1; s += 2) {
    push();
    translate(s * 1.05, 0, 0.08);
    fill(0.24, 0.16, 0.10);
    box(0.14, 0.44, 1.48);
    pop();
  }

  // Tiered tin-lead principal flue pipe ranks (V-tower + flats)
  const nP = Math.floor(pipes);
  for (let i = 0; i < nP; i++) {
    const u = i / max(1, nP - 1);
    const x = (u - 0.5) * 1.88;
    const centerDist = Math.abs(u - 0.5) * 2.0;
    // Cathedral mitered height profile: tall outer towers + tall center tower
    const profile = 0.55 + 0.52 * Math.cos(centerDist * Math.PI * 1.5) + 0.28 * centerDist;
    const breathe = 1.0 + swell * Math.sin(t * 1.8 + i * 0.45);
    const h = Math.max(0.38, profile * 1.05 * breathe);
    const rad = 0.022 + 0.018 * (h / 1.4);

    // Pipe foot cone/collar
    push();
    translate(x, -0.04, -0.46);
    fill(0.68, 0.71, 0.75);
    cylinder(rad * 0.72, 0.12);
    pop();

    // Burnished tin resonator cylinder
    push();
    translate(x, -0.04, -0.40 + h * 0.5);
    const sheen = 0.78 + 0.14 * (1.0 - centerDist);
    fill(sheen, sheen + 0.02, sheen + 0.05);
    cylinder(rad, h);
    pop();
  }

  // Horizontal brass chamade trumpet reeds projecting forward
  for (let c = -5; c <= 5; c++) {
    const cx = c * 0.15;
    const len = 0.42 + (5 - Math.abs(c)) * 0.05;
    push();
    translate(cx, 0.22 + len * 0.35, -0.22);
    rotateX(1.38);
    fill(0.82, 0.65, 0.26);
    cylinder(0.018, len);
    pop();
  }
}