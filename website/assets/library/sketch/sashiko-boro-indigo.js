// Sashiko Boro Indigo - Infinite Library (Sketch 2D)
param("patches", 7, 4, 12);
param("stitchDensity", 14, 8, 22);
param("weaveGrain", 0.35, 0.0, 1.0);
param("drift", 0.15, 0.0, 0.6);

function draw(t) {
  // Deep aizome indigo base (#102342)
  background(0.063, 0.137, 0.259);
  const w = width;
  const h = height;
  const ph = t * drift;

  // Fine woven cotton warp/weft texture
  strokeWeight(1.0);
  const step = 12;
  for (let i = 0; i < w; i += step) {
    const shade = 0.08 + 0.04 * sin(i * 0.17);
    stroke(0.14 + shade, 0.26 + shade, 0.44 + shade, 0.22 * weaveGrain);
    line(i, 0, i, h);
  }
  for (let j = 0; j < h; j += step) {
    const shade = 0.08 + 0.04 * cos(j * 0.19);
    stroke(0.12 + shade, 0.22 + shade, 0.38 + shade, 0.20 * weaveGrain);
    line(0, j, w, j);
  }

  // Layered boro textile patches (faded indigo, slate denim, raw linen-ochre)
  const nP = floor(patches);
  const patchPalette = [
    [0.157, 0.294, 0.494], // medium indigo (#284B7E)
    [0.349, 0.478, 0.643], // weathered sky indigo (#597AA4)
    [0.561, 0.659, 0.784], // pale washed denim (#8FA8C8)
    [0.643, 0.561, 0.431], // raw linen-ochre (#A48F6E)
    [0.094, 0.184, 0.333], // deep navy (#182F55)
  ];

  const patchRects = [];
  for (let p = 0; p < nP; p++) {
    const u = (p * 0.6180339887) % 1.0;
    const v = ((p * 0.381966) + 0.13) % 1.0;
    const pw = w * (0.26 + 0.24 * ((p * 0.37) % 1.0));
    const phh = h * (0.24 + 0.26 * ((p * 0.53) % 1.0));
    const px = w * 0.08 + u * (w * 0.84 - pw);
    const py = h * 0.08 + v * (h * 0.84 - phh);
    const col = patchPalette[p % patchPalette.length];

    // Subtle fabric fold shadow
    noStroke();
    fill(0.03, 0.06, 0.12, 0.45);
    rect(px + 6, py + 7, pw, phh);

    // Patch body
    fill(col[0], col[1], col[2], 0.92);
    rect(px, py, pw, phh);

    // Frayed selvedge micro-threads along patch perimeter
    stroke(0.84, 0.80, 0.72, 0.38);
    strokeWeight(1.1);
    for (let k = 0; k < pw; k += 9) {
      const f = 3.5 + 4.0 * sin(k * 0.7 + p * 2.1);
      line(px + k, py - f * 0.5, px + k, py + 2);
      line(px + k, py + phh - 2, px + k, py + phh + f * 0.5);
    }
    patchRects.push({ x: px, y: py, w: pw, h: phh });
  }

  // Rhythmic sashiko running-stitch columns across the whole cloth
  const cols = floor(stitchDensity);
  const colW = (w * 0.86) / cols;
  const dashLen = 14;
  const gapLen = 10;
  for (let c = 0; c <= cols; c++) {
    const x = w * 0.07 + c * colW;
    const offset = ((c % 2) * 12) + sin(ph + c * 0.4) * 3.0;
    stroke(0.925, 0.902, 0.851, 0.82);
    strokeWeight(2.1);
    for (let y = h * 0.05 + offset; y < h * 0.94; y += dashLen + gapLen) {
      line(x, y, x, min(y + dashLen, h * 0.95));
    }
  }

  // Juji-tsunagi (interlocking cross-stitch) sashiko motif inside selected patches
  for (let idx = 0; idx < patchRects.length; idx++) {
    if (idx % 2 !== 0) continue;
    const r = patchRects[idx];
    const stepG = 28;
    stroke(0.945, 0.925, 0.882, 0.88);
    strokeWeight(1.8);
    for (let gx = r.x + 18; gx < r.x + r.w - 14; gx += stepG) {
      for (let gy = r.y + 18; gy < r.y + r.h - 14; gy += stepG) {
        line(gx - 6, gy, gx + 6, gy);
        line(gx, gy - 6, gx, gy + 6);
      }
    }
  }
}
