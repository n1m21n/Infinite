// Bruel & Kjaer Oscillator Dial - Infinite Library (Sketch 2D)
param("sweep", 0.35, 0.0, 1.0);
param("ticks", 48, 24, 96);
param("glow", 0.78, 0.2, 1.0);
param("meter", 0.55, 0.0, 1.0);

function draw(t) {
  const w = width;
  const h = height;
  // Anodized sage-grey instrument faceplate (#A7B0AA)
  background(0.655, 0.690, 0.667);

  // Subtle brushed aluminum horizontal grain
  strokeWeight(1.0);
  for (let y = 0; y < h; y += 6) {
    const a = 0.035 + 0.025 * sin(y * 0.37);
    stroke(0.95, 0.96, 0.94, a);
    line(0, y, w, y);
  }

  // Outer recessed dark chassis bezel
  const pad = w * 0.045;
  noFill();
  strokeWeight(w * 0.016);
  stroke(0.11, 0.125, 0.135, 0.95);
  rect(pad, pad, w - pad * 2, h - pad * 2);

  // Inner engraved calibration border
  strokeWeight(1.2);
  stroke(0.18, 0.20, 0.21, 0.55);
  rect(pad * 1.45, pad * 1.45, w - pad * 2.9, h - pad * 2.9);

  // Corner mounting screws
  const scOff = pad * 1.95;
  const corners = [
    [scOff, scOff],
    [w - scOff, scOff],
    [scOff, h - scOff],
    [w - scOff, h - scOff],
  ];
  for (let c = 0; c < corners.length; c++) {
    const cx = corners[c][0];
    const cy = corners[c][1];
    fill(0.24, 0.26, 0.27);
    stroke(0.08, 0.09, 0.10);
    strokeWeight(1.5);
    ellipse(cx, cy, w * 0.022, w * 0.022);
    stroke(0.10, 0.11, 0.12);
    line(cx - w * 0.007, cy - w * 0.005, cx + w * 0.007, cy + w * 0.005);
  }

  // Main Frequency Vernier Dial (lower-center)
  const dx = w * 0.50;
  const dy = h * 0.60;
  const dialR = w * 0.285;

  // Bakelite outer ring shadow & rim
  fill(0.10, 0.11, 0.12);
  noStroke();
  ellipse(dx, dy, dialR * 2.12, dialR * 2.12);

  // Warm backlit amber scale plate (#F2DEC0)
  fill(0.949 * glow, 0.871 * glow, 0.753 * glow);
  stroke(0.16, 0.17, 0.18);
  strokeWeight(2.0);
  ellipse(dx, dy, dialR * 1.94, dialR * 1.94);

  // Inner scale track rings
  noFill();
  stroke(0.14, 0.15, 0.16, 0.75);
  strokeWeight(1.6);
  ellipse(dx, dy, dialR * 1.66, dialR * 1.66);
  strokeWeight(1.0);
  ellipse(dx, dy, dialR * 1.32, dialR * 1.32);

  // Logarithmic radial tick marks
  const nTicks = Math.floor(ticks);
  const aStart = 0.72 * PI;
  const aSpan = 1.56 * PI;
  for (let i = 0; i <= nTicks; i++) {
    const u = i / nTicks;
    const ang = aStart + u * aSpan;
    const isMajor = (i % 6 === 0);
    const isMid = (i % 3 === 0);
    const r0 = dialR * (isMajor ? 0.66 : isMid ? 0.73 : 0.79);
    const r1 = dialR * 0.90;
    strokeWeight(isMajor ? 2.4 : isMid ? 1.5 : 0.9);
    stroke(0.10, 0.11, 0.12, isMajor ? 0.95 : 0.75);
    line(dx + cos(ang) * r0, dy + sin(ang) * r0, dx + cos(ang) * r1, dy + sin(ang) * r1);
  }

  // Sweep pointer needle + vernier shadow
  const ptrU = 0.5 + 0.42 * sin(t * (0.4 + sweep * 1.4));
  const ptrAng = aStart + ptrU * aSpan;
  strokeWeight(4.0);
  stroke(0.851, 0.467, 0.141, 0.92);
  line(dx + cos(ptrAng) * (dialR * 0.28), dy + sin(ptrAng) * (dialR * 0.28),
       dx + cos(ptrAng) * (dialR * 0.89), dy + sin(ptrAng) * (dialR * 0.89));

  // Central knurled bakelite tuning knob
  fill(0.11, 0.12, 0.13);
  stroke(0.28, 0.30, 0.31);
  strokeWeight(2.0);
  ellipse(dx, dy, dialR * 0.76, dialR * 0.76);

  // Knurl flutes around knob
  const flutes = 24;
  for (let k = 0; k < flutes; k++) {
    const ka = (k / flutes) * TAU + ptrAng;
    stroke(0.26, 0.28, 0.29, 0.65);
    strokeWeight(1.5);
    line(dx + cos(ka) * (dialR * 0.31), dy + sin(ka) * (dialR * 0.31),
         dx + cos(ka) * (dialR * 0.38), dy + sin(ka) * (dialR * 0.38));
  }
  fill(0.17, 0.18, 0.19);
  noStroke();
  ellipse(dx, dy, dialR * 0.46, dialR * 0.46);

  // Upper VU / Harmonic Level Meter Window
  const mx = w * 0.50;
  const my = h * 0.21;
  const mw = w * 0.38;
  const mh = h * 0.15;
  fill(0.10, 0.11, 0.12);
  stroke(0.24, 0.26, 0.27);
  strokeWeight(2.0);
  rect(mx - mw * 0.52, my - mh * 0.56, mw * 1.04, mh * 1.12);

  fill(0.953 * glow, 0.902 * glow, 0.796 * glow);
  noStroke();
  rect(mx - mw * 0.47, my - mh * 0.46, mw * 0.94, mh * 0.92);

  // VU Arc & ticks
  const pivotX = mx;
  const pivotY = my + mh * 0.52;
  const mRad = mh * 0.84;
  noFill();
  stroke(0.12, 0.13, 0.14, 0.85);
  strokeWeight(1.4);
  beginShape();
  for (let s = 0; s <= 28; s++) {
    const a = -2.35 + (s / 28) * 1.56;
    vertex(pivotX + cos(a) * mRad, pivotY + sin(a) * mRad);
  }
  endShape();

  for (let i = 0; i <= 14; i++) {
    const a = -2.35 + (i / 14) * 1.56;
    stroke(i >= 11 ? 0.80 : 0.12, i >= 11 ? 0.18 : 0.13, i >= 11 ? 0.14 : 0.14, 0.9);
    strokeWeight(i % 2 === 0 ? 2.0 : 1.0);
    line(pivotX + cos(a) * (mRad * 0.86), pivotY + sin(a) * (mRad * 0.86),
         pivotX + cos(a) * (mRad * 1.04), pivotY + sin(a) * (mRad * 1.04));
  }

  const mAng = -2.35 + (0.55 + 0.36 * sin(t * 2.1 + meter * 3.0)) * 1.56;
  stroke(0.10, 0.11, 0.12);
  strokeWeight(2.2);
  line(pivotX, pivotY, pivotX + cos(mAng) * (mRad * 1.02), pivotY + sin(mAng) * (mRad * 1.02));
}