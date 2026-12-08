// Hakone Yosegi Marquetry - Infinite Library (Sketch 2D)
param("bands", 6, 3, 10);
param("detail", 8, 4, 14);
param("drift", 0.25, 0.0, 1.0);

function drawDiamond(cx, cy, rx, ry, col) {
  fill(col[0], col[1], col[2], col[3] || 1.0);
  beginShape();
  vertex(cx, cy - ry);
  vertex(cx + rx, cy);
  vertex(cx, cy + ry);
  vertex(cx - rx, cy);
  endShape(true);
}

function drawAsanohaCell(cx, cy, r, hinoki, cedar, walnut) {
  // Six-pointed hemp-leaf star facets with alternating wood grain tones
  for (let k = 0; k < 6; k++) {
    const a0 = (k * TAU) / 6.0;
    const a1 = ((k + 1) * TAU) / 6.0;
    const am = (a0 + a1) * 0.5;
    const x0 = cx + cos(a0) * r;
    const y0 = cy + sin(a0) * r;
    const x1 = cx + cos(a1) * r;
    const y1 = cy + sin(a1) * r;
    const xm = cx + cos(am) * (r * 0.52);
    const ym = cy + sin(am) * (r * 0.52);

    const cA = k % 2 === 0 ? hinoki : cedar;
    const cB = k % 2 === 0 ? cedar : walnut;
    fill(cA[0], cA[1], cA[2]);
    beginShape();
    vertex(cx, cy);
    vertex(x0, y0);
    vertex(xm, ym);
    endShape(true);

    fill(cB[0], cB[1], cB[2]);
    beginShape();
    vertex(cx, cy);
    vertex(xm, ym);
    vertex(x1, y1);
    endShape(true);
  }
  stroke(0.11, 0.07, 0.04, 0.72);
  strokeWeight(1.4);
  noFill();
  for (let k = 0; k < 6; k++) {
    const a = (k * TAU) / 6.0;
    line(cx, cy, cx + cos(a) * r, cy + sin(a) * r);
  }
}

function draw(t) {
  const w = width;
  const h = height;
  // Smoked walnut lacquered ground
  background(0.115, 0.078, 0.048);

  const hinoki = [0.910, 0.835, 0.659];
  const cedar = [0.722, 0.482, 0.227];
  const chestnut = [0.349, 0.200, 0.098];
  const ebony = [0.122, 0.078, 0.047];

  const margin = min(w, h) * 0.08;
  const span = min(w, h) - margin * 2.0;
  const ox = (w - span) * 0.5;
  const oy = (h - span) * 0.5;

  // Diagonal Yosegi mitered parquetry field
  push();
  translate(w * 0.5, h * 0.5);
  rotate(-0.785398);

  const bandCount = Math.floor(bands);
  const bandW = (span * 1.45) / bandCount;
  const cells = Math.floor(detail);
  const cellLen = (span * 1.45) / cells;
  const phase = t * drift * 0.18;

  for (let b = 0; b < bandCount; b++) {
    const bx = -span * 0.725 + (b + 0.5) * bandW;
    // Band backing
    noStroke();
    fill(b % 2 === 0 ? 0.19 : 0.14, b % 2 === 0 ? 0.12 : 0.09, b % 2 === 0 ? 0.07 : 0.05);
    rect(bx - bandW * 0.48, -span * 0.75, bandW * 0.96, span * 1.5);

    const mode = b % 3;
    for (let c = -1; c <= cells + 1; c++) {
      const cy = -span * 0.725 + (c + 0.5 + (b % 2 === 0 ? phase : -phase) % 1.0) * cellLen;
      if (mode === 0) {
        // Asa-no-ha hemp-leaf star mosaic
        drawAsanohaCell(bx, cy, min(bandW, cellLen) * 0.44, hinoki, cedar, chestnut);
      } else if (mode === 1) {
        // Nested Yosegi diamond inlay
        noStroke();
        drawDiamond(bx, cy, bandW * 0.40, cellLen * 0.42, chestnut);
        drawDiamond(bx, cy, bandW * 0.28, cellLen * 0.30, cedar);
        drawDiamond(bx, cy, bandW * 0.16, cellLen * 0.17, hinoki);
        drawDiamond(bx, cy, bandW * 0.06, cellLen * 0.065, ebony);
      } else {
        // Woven basketry / Ichimatsu stepped blocks
        const halfW = bandW * 0.21;
        const halfH = cellLen * 0.21;
        noStroke();
        fill(hinoki[0], hinoki[1], hinoki[2]);
        rect(bx - halfW * 1.9, cy - halfH * 1.9, halfW * 1.75, halfH * 1.75);
        rect(bx + halfW * 0.15, cy + halfH * 0.15, halfW * 1.75, halfH * 1.75);
        fill(cedar[0], cedar[1], cedar[2]);
        rect(bx + halfW * 0.15, cy - halfH * 1.9, halfW * 1.75, halfH * 1.75);
        rect(bx - halfW * 1.9, cy + halfH * 0.15, halfW * 1.75, halfH * 1.75);
      }
    }

    // Fine hinoki miter rule between bands
    stroke(hinoki[0], hinoki[1], hinoki[2], 0.75);
    strokeWeight(2.0);
    line(bx + bandW * 0.49, -span * 0.75, bx + bandW * 0.49, span * 0.75);
  }
  pop();

  // Outer lacquered frame mask
  noFill();
  stroke(0.08, 0.055, 0.035);
  strokeWeight(margin * 2.0);
  rect(0, 0, w, h);

  // Brass inlay hairline border
  noFill();
  stroke(0.910, 0.835, 0.659, 0.85);
  strokeWeight(2.5);
  rect(ox, oy, span, span);
}
