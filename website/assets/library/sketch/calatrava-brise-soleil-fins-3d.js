// Calatrava Brise Soleil Fins 3D - Infinite Library (Sketch 3D)
param("fins", 32, 16, 44);
param("spread", 0.78, 0.45, 1.1);
param("spin", 0.14, 0.0, 0.5);

function draw(t) {
  rotateX(0.68);
  rotateZ(t * spin + 0.42);

  // Slate-limestone stepped architectural plaza plinth
  push();
  translate(0, 0, -0.78);
  fill(0.14, 0.17, 0.21);
  cylinder(1.42, 0.07);
  pop();

  push();
  translate(0, 0, -0.71);
  fill(0.24, 0.28, 0.33);
  cylinder(1.12, 0.05);
  pop();

  // Tilted central steel spine mast
  push();
  translate(-0.08, 0, 0.02);
  rotateY(0.28);
  fill(0.78, 0.82, 0.87);
  box(0.075, 0.095, 1.65);
  pop();

  // Symmetrical fanned kinetic wing louvers
  const nFins = Math.floor(fins);
  const breathe = 0.08 * Math.sin(t * 0.65);
  for (let i = 0; i < nFins; i++) {
    const u = i / max(1, nFins - 1); // 0..1 along spine
    const zBase = -0.52 + u * 1.18;
    const xBase = -0.08 + u * 0.24;
    const wingLen = 0.28 + 1.05 * Math.sin(u * Math.PI * 0.78 + 0.18);
    const fanAngle = (spread + breathe) * (0.28 + 0.72 * u);

    for (let side = -1; side <= 1; side += 2) {
      push();
      translate(xBase, side * wingLen * 0.48, zBase);
      rotateX(side * fanAngle * 0.62);
      rotateZ(side * 0.18 * (1.0 - u));
      const shade = 0.84 + 0.12 * u;
      fill(shade, shade + 0.02, shade + 0.05);
      box(0.042, wingLen, 0.024);
      pop();
    }
  }

  // Slender tension stay cables from mast crown to plinth rim
  for (let c = -3; c <= 3; c++) {
    if (c === 0) continue;
    const yOff = c * 0.26;
    push();
    translate(-0.36, yOff * 0.5, -0.04);
    rotateY(-0.46);
    rotateZ(c * 0.11);
    fill(0.55, 0.60, 0.68);
    box(0.012, 0.012, 1.38);
    pop();
  }
}
