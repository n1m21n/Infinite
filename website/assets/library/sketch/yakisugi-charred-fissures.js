// Yakisugi Charred Fissures - Infinite Library (Sketch 2D)
param("planks", 5, 3, 9);
param("fissures", 34, 18, 56);
param("charDepth", 0.72, 0.2, 1.0);
param("ember", 0.25, 0.0, 1.0);

function draw(t) {
  const w = width;
  const h = height;
  // Deep carbonized obsidian ground (#0C0B0A)
  background(0.047, 0.043, 0.039);

  const nPlanks = Math.floor(planks);
  const nFiss = Math.floor(fissures);
  const margin = w * 0.055;
  const pw = (w - 2 * margin) / nPlanks;

  // Primary vertical charred grain ridges per plank
  for (let p = 0; p < nPlanks; p++) {
    const px0 = margin + p * pw;
    const cols = 10;
    const cw = pw / cols;

    for (let c = 0; c < cols; c++) {
      const xBase = px0 + (c + 0.5) * cw;
      const ridgeTone = 0.14 + 0.12 * sin(p * 2.1 + c * 0.85) + 0.06 * cos(c * 1.7);

      // Undulating vertical carbon ridge
      noFill();
      strokeWeight(cw * 0.76);
      stroke(ridgeTone, ridgeTone * 0.96, ridgeTone * 0.91, 0.92);
      beginShape();
      const segs = 28;
      for (let s = 0; s <= segs; s++) {
        const u = s / segs;
        const y = margin + u * (h - 2 * margin);
        const wave = sin(u * 9.0 + p * 3.1 + c * 1.3 + t * 0.15) * cw * 0.22;
        vertex(xBase + wave, y);
      }
      endShape();

      // Ash-silver drybrush highlight along raised ridge crest
      strokeWeight(cw * 0.24);
      const ash = 0.42 + 0.24 * (1.0 - charDepth) + 0.12 * sin(p + c * 2.3);
      stroke(ash, ash * 0.96, ash * 0.90, 0.55);
      beginShape();
      for (let s = 0; s <= segs; s++) {
        const u = s / segs;
        const y = margin + u * (h - 2 * margin);
        const wave = sin(u * 9.0 + p * 3.1 + c * 1.3 + t * 0.15) * cw * 0.22 - cw * 0.12;
        vertex(xBase + wave, y);
      }
      endShape();
    }

    // Secondary horizontal alligator-skin thermal check-cracks
    for (let f = 0; f < nFiss; f++) {
      const seed = p * 73.1 + f * 19.7;
      const fy = margin + ((f + 0.35 + 0.3 * sin(seed)) / nFiss) * (h - 2 * margin);
      const gapH = h * (0.004 + 0.005 * (0.5 + 0.5 * cos(seed * 2.1)));
      noStroke();
      fill(0.03, 0.028, 0.025, 0.95);
      rect(px0 + 2, fy, pw - 4, gapH);

      // Fine silvered fracture lip above crack
      strokeWeight(1.3);
      stroke(0.68, 0.65, 0.60, 0.42);
      line(px0 + 4, fy - 1.0, px0 + pw - 4, fy - 1.0);

      // Subtle warm heartwood / ember peek in rare deep checks
      if (((p * 7 + f * 13) % 19) === 0) {
        fill(0.79 * (0.5 + 0.5 * ember), 0.44 * (0.5 + 0.5 * ember), 0.18, 0.85);
        rect(px0 + pw * 0.22, fy + gapH * 0.15, pw * 0.48, gapH * 0.65);
      }
    }

    // Vertical tongue-and-groove plank shadow seam
    if (p > 0) {
      noStroke();
      fill(0.02, 0.02, 0.02, 0.98);
      rect(px0 - 3, margin, 6, h - 2 * margin);
    }
  }

  // Framing architectural border
  noFill();
  strokeWeight(3.0);
  stroke(0.28, 0.26, 0.24, 0.85);
  rect(margin, margin, w - 2 * margin, h - 2 * margin);
}