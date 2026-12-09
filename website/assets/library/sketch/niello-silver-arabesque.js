// Niello Silver Arabesque - Infinite Library (Sketch 2D)
param("folds", 8, 6, 12);
param("hatch", 14, 6, 24);
param("scroll", 0.55, 0.1, 1.0);
param("drift", 0.12, 0.0, 0.5);

function draw(t) {
  // Obsidian sulfide niello ground (#0E0E10)
  background(0.055, 0.055, 0.063);
  const cx = width * 0.5;
  const cy = height * 0.5;
  const R = min(width, height) * 0.41;

  // Fine horizontal burin background ruling
  strokeWeight(0.65);
  stroke(0.784, 0.800, 0.816, 0.10);
  for (let y = height * 0.08; y <= height * 0.92; y += 8) {
    line(width * 0.08, y, width * 0.92, y);
  }

  // Gilded brass outer diptych frame (#B8933B)
  noFill();
  strokeWeight(3.0);
  stroke(0.722, 0.576, 0.231, 0.88);
  rect(width * 0.065, height * 0.065, width * 0.87, height * 0.87);
  strokeWeight(1.1);
  stroke(0.784, 0.800, 0.816, 0.55);
  rect(width * 0.08, height * 0.08, width * 0.84, height * 0.84);

  // Corner rosette studs
  const cOff = width * 0.08;
  const corners = [
    [cOff, cOff], [width - cOff, cOff],
    [width - cOff, height - cOff], [cOff, height - cOff]
  ];
  for (let i = 0; i < 4; i++) {
    const px = corners[i][0];
    const py = corners[i][1];
    fill(0.722, 0.576, 0.231, 0.9);
    noStroke();
    circle(px, py, 7);
    noFill();
    stroke(0.784, 0.800, 0.816, 0.75);
    strokeWeight(1.0);
    circle(px, py, 14);
  }

  translate(cx, cy);
  rotate(t * drift * 0.35);

  // Outer silver-inlaid ring & punched stipple beads
  noFill();
  strokeWeight(2.2);
  stroke(0.784, 0.800, 0.816, 0.88);
  circle(0, 0, R);
  strokeWeight(1.0);
  stroke(0.722, 0.576, 0.231, 0.75);
  circle(0, 0, R * 0.93);

  const nBeads = folds * 6;
  noStroke();
  fill(0.784, 0.800, 0.816, 0.82);
  for (let i = 0; i < nBeads; i++) {
    const a = (i / nBeads) * TAU;
    circle(cos(a) * R * 0.965, sin(a) * R * 0.965, 2.4);
  }

  // Primary engraved silver petals with burin hatching
  for (let f = 0; f < folds; f++) {
    const a0 = (f / folds) * TAU;
    push();
    rotate(a0);

    // Silver foliate arch
    noFill();
    strokeWeight(2.0);
    stroke(0.82, 0.84, 0.86, 0.92);
    beginShape();
    const nPts = 28;
    for (let k = 0; k <= nPts; k++) {
      const u = k / nPts;
      const ang = (u - 0.5) * (TAU / folds) * 0.86;
      const rad = R * (0.28 + 0.58 * sin(u * PI));
      vertex(cos(ang) * rad, sin(ang) * rad);
    }
    endShape();

    // Parallel burin shading lines inside each petal
    strokeWeight(0.9);
    stroke(0.65, 0.68, 0.72, 0.52);
    for (let hIdx = 1; hIdx < hatch; hIdx++) {
      const hu = hIdx / hatch;
      const rIn = R * (0.30 + 0.48 * hu);
      const span = (TAU / folds) * 0.35 * sin(hu * PI);
      line(cos(-span) * rIn, sin(-span) * rIn, cos(span) * rIn, sin(span) * rIn);
    }

    // Interlaced S-scroll tendril
    strokeWeight(1.5);
    stroke(0.722, 0.576, 0.231, 0.80);
    beginShape();
    for (let k = 0; k <= 24; k++) {
      const u = k / 24;
      const rS = R * (0.34 + u * 0.46);
      const th = sin(u * PI * 2.0) * 0.14 * scroll;
      vertex(cos(th) * rS, sin(th) * rS);
    }
    endShape();
    pop();
  }

  // Inner star polygon & burnished center boss
  noFill();
  strokeWeight(1.8);
  stroke(0.85, 0.87, 0.90, 0.92);
  beginShape();
  for (let i = 0; i <= folds * 2; i++) {
    const a = (i * TAU) / (folds * 2);
    const r = i % 2 === 0 ? R * 0.27 : R * 0.14;
    vertex(cos(a) * r, sin(a) * r);
  }
  endShape();

  fill(0.722, 0.576, 0.231, 0.90);
  noStroke();
  circle(0, 0, R * 0.065);
}
