// Aalto Viipuri Acoustic 3D - Infinite Library (Sketch 3D)
param("ribs", 24, 12, 36);
param("waveAmp", 0.34, 0.1, 0.7);
param("orbit", 0.15, 0.0, 0.5);

function draw(t) {
  const nR = floor(ribs);
  scale(0.54);
  rotateY(0.52 + sin(t * orbit) * 0.25);
  rotateX(0.28);

  // Dark Finnish granite floor plinth
  push();
  translate(0, -1.25, 0);
  fill(0.16, 0.17, 0.19);
  box(3.8, 0.16, 3.2);
  pop();

  // Crisp white plaster architectural side walls (cutaway section)
  push();
  translate(-1.75, -0.1, 0);
  fill(0.92, 0.91, 0.88);
  box(0.16, 2.2, 3.0);
  pop();

  push();
  translate(0, -0.1, -1.45);
  fill(0.88, 0.87, 0.84);
  box(3.6, 2.2, 0.16);
  pop();

  // Clerestory window mullions on back wall
  for (let m = -3; m <= 3; m++) {
    push();
    translate(m * 0.48, 0.55, -1.35);
    fill(0.22, 0.24, 0.26);
    box(0.04, 0.85, 0.04);
    pop();
  }

  // Undulating Karelian birch acoustic ceiling ribs
  const spanX = 3.2;
  const stepX = spanX / nR;
  for (let i = 0; i < nR; i++) {
    const u = i / max(1, nR - 1);
    const px = -spanX * 0.5 + u * spanX;
    const waveY = 0.65 + sin(u * PI * 2.5 + t * 0.35) * waveAmp + 0.12 * cos(u * PI * 4.0);
    const slope = cos(u * PI * 2.5 + t * 0.35) * waveAmp * 0.65;

    push();
    translate(px, waveY, 0.05);
    rotateZ(slope * 0.35);
    // Warm honeyed birch slat
    fill(0.835 - 0.08 * (i % 2), 0.686 - 0.06 * (i % 2), 0.471 - 0.04 * (i % 2));
    box(stepX * 0.78, 0.08, 2.75);
    pop();

    // Subtle ceiling suspension struts
    if (i % 4 === 0) {
      push();
      translate(px, waveY + 0.28, 0.05);
      fill(0.24, 0.25, 0.27);
      box(0.03, 0.48, 2.6);
      pop();
    }
  }

  // Reading room birch tables below
  for (let row = -1; row <= 1; row += 2) {
    push();
    translate(0, -0.92, row * 0.65);
    fill(0.76, 0.60, 0.40);
    box(2.4, 0.07, 0.48);
    pop();
  }
}
