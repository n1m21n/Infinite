// Riley Undulating Moire - Infinite Library (Sketch 2D)
param("bands", 34, 18, 56);
param("wave_amp", 0.048, 0.015, 0.095);
param("phase_warp", 2.4, 0.8, 4.5);
param("drift", 0.35, 0.0, 1.2);

function draw(t) {
  // Warm archival ivory ground (#F4EFE6)
  background(0.957, 0.937, 0.902);
  const w = width;
  const h = height;
  const margin = w * 0.065;
  const innerW = w - margin * 2;
  const innerH = h - margin * 2;
  const ph = t * drift;

  const nBands = floor(bands);
  const segs = 72;

  // Alternating undulating wave ribbons with harmonic frequency compression
  noStroke();
  for (let b = 0; b < nBands; b++) {
    const u0 = b / nBands;
    const u1 = (b + 1) / nBands;

    // Compression near center-left & center-right optical focal nodes
    const comp0 = u0 + 0.032 * sin(u0 * 6.28318 * 2.0 + ph * 0.7);
    const comp1 = u1 + 0.032 * sin(u1 * 6.28318 * 2.0 + ph * 0.7);

    const isAccentOchre = (b % 11 === 4);
    const isAccentCobalt = (b % 11 === 9);

    if (b % 2 === 0) {
      if (isAccentOchre) {
        fill(0.851, 0.478, 0.169); // #D97A2B burnt ochre
      } else if (isAccentCobalt) {
        fill(0.118, 0.294, 0.541); // #1E4B8A cobalt
      } else {
        fill(0.067, 0.067, 0.078); // #111114 obsidian
      }
    } else {
      fill(0.957, 0.937, 0.902); // #F4EFE6 warm ivory
    }

    for (let s = 0; s < segs; s++) {
      const v0 = s / segs;
      const v1 = (s + 1) / segs;
      const y0 = margin + v0 * innerH;
      const y1 = margin + v1 * innerH;

      const wave0 = sin(v0 * 6.28318 * phase_warp + u0 * 4.5 + ph) * wave_amp * innerW
                  + 0.35 * sin(v0 * 6.28318 * (phase_warp * 2.0) - u0 * 3.0 - ph * 0.6) * wave_amp * innerW;
      const wave1 = sin(v1 * 6.28318 * phase_warp + u0 * 4.5 + ph) * wave_amp * innerW
                  + 0.35 * sin(v1 * 6.28318 * (phase_warp * 2.0) - u0 * 3.0 - ph * 0.6) * wave_amp * innerW;

      const x0L = margin + comp0 * innerW + wave0;
      const x0R = margin + comp1 * innerW + wave0;
      const x1L = margin + comp0 * innerW + wave1;
      const x1R = margin + comp1 * innerW + wave1;

      quad(x0L, y0, x0R, y0, x1R, y1, x1L, y1);
    }
  }

  // Crisp gallery frame border mask
  noStroke();
  fill(0.957, 0.937, 0.902);
  rect(0, 0, w, margin);
  rect(0, h - margin, w, margin);
  rect(0, 0, margin, h);
  rect(w - margin, 0, margin, h);

  // Fine technical hairline border & corner ticks
  noFill();
  stroke(0.067, 0.067, 0.078, 0.85);
  strokeWeight(2.0);
  rect(margin, margin, innerW, innerH);
}
