// Marey Chronophotograph Trace - Infinite Library (Sketch 2D)
param("exposures", 18, 8, 32);
param("stride", 0.72, 0.3, 1.2);
param("cadence", 0.55, 0.1, 1.5);
param("vectors", 1, 0, 1);

function draw(t) {
  // Deep matte obsidian plate (#11100F)
  background(0.067, 0.063, 0.059);
  const w = width;
  const h = height;
  const margin = w * 0.072;
  const innerW = w - margin * 2;
  const innerH = h - margin * 2;
  const ph = t * cadence;

  // Faint archival measurement grid
  stroke(0.91, 0.875, 0.808, 0.08);
  strokeWeight(0.8);
  for (let i = 0; i <= 12; i++) {
    const gx = margin + (i / 12) * innerW;
    const gy = margin + (i / 12) * innerH;
    line(gx, margin, gx, margin + innerH);
    line(margin, gy, margin + innerW, gy);
  }

  // Ground baseline & calibration ruler ticks
  const baseY = h * 0.74;
  stroke(0.91, 0.875, 0.808, 0.45);
  strokeWeight(1.5);
  line(margin, baseY, w - margin, baseY);
  for (let i = 0; i <= 36; i++) {
    const tx = margin + (i / 36) * innerW;
    const th = (i % 6 === 0) ? 12 : 5;
    line(tx, baseY, tx, baseY + th);
  }

  const nExp = floor(exposures);
  // Stroboscopic overlapping articulated kinematic figures
  for (let k = 0; k < nExp; k++) {
    const u = k / (nExp - 1);
    const theta = u * 4.712 + ph;
    const cx = margin + innerW * (0.12 + 0.76 * u);
    const cy = h * 0.46 - abs(sin(theta)) * h * 0.12 * stride;

    const fade = 0.22 + 0.68 * sin(u * 3.14159);
    const isKey = (k % 4 === 0);

    // Kinematic joint positions (hip, knee, ankle, shoulder, wrist)
    const hipX = cx;
    const hipY = cy;
    const kneeX = hipX + sin(theta * 1.0) * w * 0.075 * stride;
    const kneeY = hipY + cos(theta * 0.5) * h * 0.095 + h * 0.06;
    const footX = kneeX + sin(theta - 0.65) * w * 0.085 * stride;
    const footY = min(baseY - 4, kneeY + h * 0.11);

    const knee2X = hipX - sin(theta * 1.0) * w * 0.070 * stride;
    const knee2Y = hipY + sin(theta * 0.5 + 1.2) * h * 0.075 + h * 0.07;
    const foot2X = knee2X - sin(theta + 0.45) * w * 0.075 * stride;
    const foot2Y = min(baseY - 4, knee2Y + h * 0.105);

    const shX = hipX + cos(theta * 0.5) * w * 0.025;
    const shY = hipY - h * 0.13;
    const headX = shX + w * 0.015;
    const headY = shY - h * 0.048;

    // Translucent ivory silhouette ribbon
    stroke(0.91, 0.875, 0.808, fade * (isKey ? 0.92 : 0.42));
    strokeWeight(isKey ? 3.2 : 1.8);
    line(headX, headY, shX, shY);
    line(shX, shY, hipX, hipY);
    line(hipX, hipY, kneeX, kneeY);
    line(kneeX, kneeY, footX, footY);
    line(hipX, hipY, knee2X, knee2Y);
    line(knee2X, knee2Y, foot2X, foot2Y);

    // Joint nodes (Marey reflective silver markers)
    noStroke();
    fill(isKey ? 0.82 : 0.91, isKey ? 0.55 : 0.875, isKey ? 0.29 : 0.808, fade * 0.95);
    const jr = isKey ? 5.2 : 3.2;
    ellipse(headX, headY, jr * 2.2, jr * 2.2);
    ellipse(shX, shY, jr * 1.4, jr * 1.4);
    ellipse(hipX, hipY, jr * 1.6, jr * 1.6);
    ellipse(kneeX, kneeY, jr * 1.3, jr * 1.3);
    ellipse(footX, footY, jr * 1.3, jr * 1.3);
  }

  // Continuous parabolic trajectory splines connecting joints across exposures
  if (vectors > 0.5) {
    noFill();
    stroke(0.788, 0.510, 0.271, 0.85);
    strokeWeight(1.8);
    beginShape();
    for (let k = 0; k < nExp; k++) {
      const u = k / (nExp - 1);
      const theta = u * 4.712 + ph;
      const cx = margin + innerW * (0.12 + 0.76 * u);
      const cy = h * 0.46 - abs(sin(theta)) * h * 0.12 * stride;
      vertex(cx, cy);
    }
    endShape();

    stroke(0.91, 0.875, 0.808, 0.55);
    strokeWeight(1.2);
    beginShape();
    for (let k = 0; k < nExp; k++) {
      const u = k / (nExp - 1);
      const theta = u * 4.712 + ph;
      const cx = margin + innerW * (0.12 + 0.76 * u);
      const cy = h * 0.46 - abs(sin(theta)) * h * 0.12 * stride - h * 0.178;
      vertex(cx + cos(theta * 0.5) * w * 0.025 + w * 0.015, cy);
    }
    endShape();
  }

  // Archival plate frame
  noFill();
  stroke(0.91, 0.875, 0.808, 0.65);
  strokeWeight(1.5);
  rect(margin, margin, innerW, innerH);
}
