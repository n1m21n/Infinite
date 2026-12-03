// Shin-Hanga Bokashi Nocturne - Infinite Library (Sketch 2D)
param("mist", 0.55, 0.1, 1.0);
param("sway", 0.35, 0.0, 1.0);
param("moonY", 0.37, 0.22, 0.52);
param("grain", 0.45, 0.0, 1.0);

function draw(t) {
  // Warm cream washi mat (#EFE6D5)
  background(0.937, 0.902, 0.835);
  const w = width;
  const h = height;
  const pad = w * 0.068;
  const pw = w - pad * 2;
  const ph = h - pad * 2;

  // Bokashi sky wash (deep Prussian blue -> misty cerulean)
  noStroke();
  const bands = 42;
  for (let i = 0; i < bands; i++) {
    const u = i / bands;
    const r = 0.035 + u * 0.145;
    const g = 0.185 + u * 0.265;
    const b = 0.310 + u * 0.225;
    fill(r, g, b);
    rect(pad, pad + u * ph, pw, ph / bands + 1.5);
  }

  // Warm amber full moon (#F2B84B) with soft halo
  const mx = pad + pw * 0.63;
  const my = pad + ph * moonY;
  const mr = pw * 0.062;
  fill(0.949, 0.722, 0.294, 0.16);
  circle(mx, my, mr * 3.1);
  fill(0.949, 0.722, 0.294, 0.96);
  circle(mx, my, mr * 2.0);

  // Drifting diagonal mist ribbons across moon & sky
  for (let m = 0; m < 5; m++) {
    const baseY = pad + ph * (0.28 + m * 0.11);
    const shift = sin(t * 0.35 + m * 1.4) * 18.0 * sway;
    fill(0.76, 0.83, 0.84, 0.16 * mist + 0.04 * (m % 2));
    beginShape();
    vertex(pad, baseY + 14);
    vertex(pad + pw * 0.35 + shift, baseY - 12);
    vertex(pad + pw, baseY - 36);
    vertex(pad + pw, baseY - 10);
    vertex(pad + pw * 0.35 + shift, baseY + 14);
    vertex(pad, baseY + 38);
    endShape();
  }

  // Distant mountain ridge silhouette
  fill(0.065, 0.205, 0.265, 0.88);
  beginShape();
  vertex(pad, pad + ph);
  vertex(pad, pad + ph * 0.67);
  vertex(pad + pw * 0.22, pad + ph * 0.61);
  vertex(pad + pw * 0.48, pad + ph * 0.65);
  vertex(pad + pw * 0.76, pad + ph * 0.56);
  vertex(pad + pw, pad + ph * 0.62);
  vertex(pad + pw, pad + ph);
  endShape();

  // Hero leaning pine trunk & branches (#0D2228)
  const wind = sin(t * 0.8) * 6.0 * sway;
  fill(0.051, 0.133, 0.157);
  beginShape();
  vertex(pad + pw * 0.16, pad + ph * 0.88);
  vertex(pad + pw * 0.21, pad + ph * 0.88);
  vertex(pad + pw * 0.45 + wind * 0.4, pad + ph * 0.34);
  vertex(pad + pw * 0.49 + wind * 0.6, pad + ph * 0.18);
  vertex(pad + pw * 0.46 + wind * 0.6, pad + ph * 0.17);
  vertex(pad + pw * 0.38 + wind * 0.3, pad + ph * 0.42);
  endShape();

  // Secondary trunks
  stroke(0.051, 0.133, 0.157);
  strokeWeight(13);
  line(pad + pw * 0.12, pad + ph * 0.88, pad + pw * 0.17 + wind * 0.3, pad + ph * 0.44);
  strokeWeight(9);
  line(pad + pw * 0.27, pad + ph * 0.88, pad + pw * 0.29 + wind * 0.4, pad + ph * 0.48);

  // Scalloped woodblock pine needle clusters
  noStroke();
  const clusters = [
    [0.48, 0.19, 0.13], [0.36, 0.25, 0.11], [0.58, 0.27, 0.12],
    [0.24, 0.35, 0.11], [0.43, 0.36, 0.13], [0.64, 0.38, 0.11],
    [0.18, 0.47, 0.11], [0.52, 0.48, 0.12], [0.34, 0.56, 0.10],
    [0.14, 0.62, 0.10]
  ];
  for (let i = 0; i < clusters.length; i++) {
    const cx = pad + pw * clusters[i][0] + wind * (0.4 + 0.05 * i);
    const cy = pad + ph * clusters[i][1];
    const cr = pw * clusters[i][2];
    fill(0.045, 0.125, 0.148);
    ellipse(cx, cy, cr * 2.1, cr * 0.86);
    fill(0.075, 0.185, 0.205, 0.85);
    ellipse(cx - cr * 0.18, cy - cr * 0.12, cr * 1.35, cr * 0.52);
  }

  // Foreground dark terraced hill & thatched eaves with lit shoji window
  fill(0.055, 0.149, 0.173);
  beginShape();
  vertex(pad, pad + ph);
  vertex(pad, pad + ph * 0.82);
  vertex(pad + pw * 0.38, pad + ph * 0.79);
  vertex(pad + pw * 0.72, pad + ph * 0.81);
  vertex(pad + pw, pad + ph * 0.83);
  vertex(pad + pw, pad + ph);
  endShape();

  // Thatched roof silhouette at lower right
  fill(0.039, 0.102, 0.125);
  beginShape();
  vertex(pad + pw * 0.68, pad + ph * 0.80);
  vertex(pad + pw * 0.77, pad + ph * 0.67);
  vertex(pad + pw * 0.89, pad + ph * 0.67);
  vertex(pad + pw * 0.98, pad + ph * 0.80);
  endShape();
  rect(pad + pw * 0.73, pad + ph * 0.79, pw * 0.21, ph * 0.12);
  // Warm lit shoji pane
  fill(0.949, 0.757, 0.349);
  rect(pad + pw * 0.84, pad + ph * 0.82, pw * 0.022, ph * 0.045);

  // Keyblock frame & red hanko seal
  noFill();
  stroke(0.051, 0.118, 0.141);
  strokeWeight(3.0);
  rect(pad, pad, pw, ph);

  noStroke();
  fill(0.765, 0.212, 0.165);
  rect(pad + pw * 0.045, pad + ph * 0.89, pw * 0.036, pw * 0.052);
  stroke(0.937, 0.902, 0.835, 0.85);
  strokeWeight(1.5);
  line(pad + pw * 0.053, pad + ph * 0.905, pad + pw * 0.073, pad + ph * 0.905);
  line(pad + pw * 0.063, pad + ph * 0.905, pad + pw * 0.063, pad + ph * 0.932);

  // Subtle baren woodgrain texture lines
  if (grain > 0.05) {
    stroke(0.95, 0.92, 0.85, 0.045 * grain);
    strokeWeight(1.0);
    for (let y = pad + 8; y < pad + ph; y += 7) {
      line(pad, y, pad + pw, y);
    }
  }
}