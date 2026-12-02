// Tanaka Illuminated Contours - Infinite Library (Sketch 2D)
param("levels", 16, 8, 24);
param("relief", 1.15, 0.5, 2.0);
param("drift", 0.18, 0.0, 0.8);
param("graticule", 8, 4, 16);

function draw(t) {
  // Warm archival parchment ground (#F2ECE0)
  background(0.949, 0.925, 0.878);
  const w = width;
  const h = height;
  const margin = w * 0.068;
  const innerW = w - margin * 2;
  const innerH = h - margin * 2;
  const ph = t * drift;

  // Bathymetric celadon basin wash
  noStroke();
  fill(0.608, 0.741, 0.753, 0.42);
  rect(margin, margin, innerW, innerH);

  const nLevels = floor(levels);
  const segs = 72;

  // Two interlocking topographic massifs + bathymetric rings
  for (let m = 0; m < 2; m++) {
    const cx = m === 0 ? w * 0.42 : w * 0.64;
    const cy = m === 0 ? h * 0.44 : h * 0.60;
    const baseR = (m === 0 ? w * 0.36 : w * 0.26) * relief;

    for (let lv = 0; lv < nLevels; lv++) {
      const u = lv / nLevels;
      const rScale = 1.0 - u * 0.88;
      const isSea = lv < 3;

      // Terrace fill
      noStroke();
      if (isSea) {
        fill(0.58 + u * 0.45, 0.74 + u * 0.25, 0.76 + u * 0.18, 0.88);
      } else {
        fill(0.95 - u * 0.20, 0.91 - u * 0.28, 0.84 - u * 0.34, 0.94);
      }

      beginShape();
      for (let i = 0; i <= segs; i++) {
        const a = (i / segs) * TAU;
        const lobe = 1.0 + 0.18 * sin(a * 3.0 + m * 1.4 + ph) + 0.11 * cos(a * 5.0 - u * 2.5);
        const rr = baseR * rScale * lobe;
        vertex(cx + cos(a) * rr, cy + sin(a) * rr * 0.86);
      }
      endShape();

      // Tanaka NW-lit contour rim: sunward (NW: a in [PI*0.75, PI*1.75]) = bright ivory, SE = deep umber
      strokeWeight(1.9);
      for (let i = 0; i < segs; i++) {
        const a0 = (i / segs) * TAU;
        const a1 = ((i + 1) / segs) * TAU;
        const am = 0.5 * (a0 + a1);
        const lobe0 = 1.0 + 0.18 * sin(a0 * 3.0 + m * 1.4 + ph) + 0.11 * cos(a0 * 5.0 - u * 2.5);
        const lobe1 = 1.0 + 0.18 * sin(a1 * 3.0 + m * 1.4 + ph) + 0.11 * cos(a1 * 5.0 - u * 2.5);
        const x0 = cx + cos(a0) * baseR * rScale * lobe0;
        const y0 = cy + sin(a0) * baseR * rScale * lobe0 * 0.86;
        const x1 = cx + cos(a1) * baseR * rScale * lobe1;
        const y1 = cy + sin(a1) * baseR * rScale * lobe1 * 0.86;

        // NW light dot product
        const nw = -cos(am) - sin(am);
        if (nw > 0.0) {
          stroke(0.985, 0.972, 0.935, 0.95);
        } else {
          stroke(0.28, 0.19, 0.14, 0.90);
        }
        line(x0, y0, x1, y1);
      }
    }
  }

  // Cartographic hairline graticule & coordinate ticks
  const nGrat = floor(graticule);
  stroke(0.30, 0.22, 0.17, 0.24);
  strokeWeight(0.8);
  for (let i = 1; i < nGrat; i++) {
    const x = margin + (i / nGrat) * innerW;
    const y = margin + (i / nGrat) * innerH;
    line(x, margin, x, margin + innerH);
    line(margin, y, margin + innerW, y);
  }

  // Crisp drafting border & corner ticks
  noFill();
  stroke(0.24, 0.17, 0.13, 0.92);
  strokeWeight(2.2);
  rect(margin, margin, innerW, innerH);
  strokeWeight(1.2);
  for (let i = 0; i <= nGrat; i++) {
    const x = margin + (i / nGrat) * innerW;
    const y = margin + (i / nGrat) * innerH;
    line(x, margin - 8, x, margin);
    line(x, margin + innerH, x, margin + innerH + 8);
    line(margin - 8, y, margin, y);
    line(margin + innerW, y, margin + innerW + 8, y);
  }
}
