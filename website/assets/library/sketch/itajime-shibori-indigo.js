// Itajime Shibori Indigo - Infinite Library (Sketch 2D)
param("folds", 6, 4, 10);
param("bleed", 0.55, 0.1, 1.0);
param("drift", 0.35, 0.0, 1.0);
param("grain", 0.45, 0.0, 1.0);

function draw(t) {
  // Warm ecru kozo linen ground (#EFE8DA)
  background(0.937, 0.910, 0.855);
  const w = width;
  const h = height;
  const pad = w * 0.065;
  const pw = w - pad * 2;
  const ph = h - pad * 2;

  // Deep indigo outer cloth border (#12203B)
  noStroke();
  fill(0.071, 0.125, 0.231);
  rect(pad, pad, pw, ph);

  const n = Math.floor(folds);
  const cw = pw / n;
  const ch = ph / n;

  for (let gy = 0; gy < n; gy++) {
    for (let gx = 0; gx < n; gx++) {
      const cx = pad + (gx + 0.5) * cw;
      const cy = pad + (gy + 0.5) * ch;
      const parity = (gx + gy) % 2;
      const wave = sin(t * 0.45 + gx * 0.7 + gy * 0.5) * drift;

      // Soft capillary dye bleed halo
      const haloR = cw * (0.34 + 0.04 * bleed + 0.02 * wave);
      push();
      translate(cx, cy);
      rotate(PI * 0.25);
      fill(0.145, 0.275, 0.485, 0.75);
      rect(-haloR, -haloR, haloR * 2, haloR * 2);

      // Clamped ecru resist diamond
      const resR = cw * (parity === 0 ? 0.26 : 0.21);
      fill(0.925, 0.895, 0.835, 0.96);
      rect(-resR, -resR, resR * 2, resR * 2);

      // Inner aizome indigo core star
      const coreR = cw * (parity === 0 ? 0.11 : 0.14) * (1.0 + 0.12 * wave);
      fill(0.085, 0.155, 0.305, 0.95);
      rect(-coreR, -coreR, coreR * 2, coreR * 2);
      pop();

      // Corner clamped resist squares
      const sq = cw * 0.12;
      fill(0.89, 0.86, 0.79, 0.85);
      const x0 = pad + gx * cw;
      const y0 = pad + gy * ch;
      rect(x0, y0, sq, sq);
      rect(x0 + cw - sq, y0 + ch - sq, sq, sq);
      rect(x0 + cw - sq, y0, sq, sq);
      rect(x0, y0 + ch - sq, sq, sq);
    }
  }

  // Fold crease lines across the clamped grid
  stroke(0.88, 0.85, 0.78, 0.38);
  strokeWeight(1.2);
  for (let i = 1; i < n; i++) {
    line(pad + i * cw, pad, pad + i * cw, pad + ph);
    line(pad, pad + i * ch, pad + pw, pad + i * ch);
  }

  // Fine woven linen warp/weft texture
  stroke(0.95, 0.93, 0.88, 0.07 * grain);
  strokeWeight(1.0);
  for (let y = pad; y < pad + ph; y += 6) {
    line(pad, y, pad + pw, y);
  }
  for (let x = pad; x < pad + pw; x += 6) {
    line(x, pad, x, pad + ph);
  }

  // Outer frame hairline
  noFill();
  stroke(0.09, 0.14, 0.24, 0.85);
  strokeWeight(2.5);
  rect(pad, pad, pw, ph);
}