// Solari Split Flap Matrix - Infinite Library (Sketch 2D)
param("rows", 7, 4, 10);
param("cols", 12, 6, 16);
param("flipPhase", 0.35, 0.0, 1.0);
param("speed", 0.4, 0.0, 1.5);

function draw(t) {
  // Deep Solari housing charcoal-slate (#161A18)
  background(0.086, 0.102, 0.094);
  const w = width;
  const h = height;
  const margin = w * 0.065;
  const boardW = w - margin * 2;
  const boardH = h - margin * 2;

  // Forest-green anodized aluminum bezel (#1E3A2F)
  noStroke();
  fill(0.118, 0.227, 0.184);
  rect(margin, margin, boardW, boardH);

  // Inner matte black display recess
  const pad = w * 0.032;
  const innerX = margin + pad;
  const innerY = margin + pad;
  const innerW = boardW - pad * 2;
  const innerH = boardH - pad * 2;
  fill(0.055, 0.063, 0.059);
  rect(innerX, innerY, innerW, innerH);

  // Header rule & Solari amber status indicator bar
  const headerH = innerH * 0.11;
  fill(0.10, 0.12, 0.11);
  rect(innerX, innerY, innerW, headerH);
  fill(0.878, 0.659, 0.180); // amber (#E0A82E)
  rect(innerX + 18, innerY + headerH * 0.35, innerW * 0.22, 6);
  fill(0.918, 0.902, 0.863, 0.55); // ivory (#EAE6DC)
  rect(innerX + innerW * 0.30, innerY + headerH * 0.35, innerW * 0.16, 6);
  rect(innerX + innerW * 0.72, innerY + headerH * 0.35, innerW * 0.18, 6);

  // Split-flap tile grid
  const nR = floor(rows);
  const nC = floor(cols);
  const gridY = innerY + headerH + 16;
  const gridH = innerH - headerH - 28;
  const gapX = 10;
  const gapY = 14;
  const tileW = (innerW - gapX * (nC + 1)) / nC;
  const tileH = (gridH - gapY * (nR + 1)) / nR;

  const ph = t * speed + flipPhase * 6.28318;

  for (let r = 0; r < nR; r++) {
    for (let c = 0; c < nC; c++) {
      const tx = innerX + gapX + c * (tileW + gapX);
      const ty = gridY + gapY + r * (tileH + gapY);

      const wave = 0.5 + 0.5 * sin(ph + r * 0.65 + c * 0.35);
      const isAmber = (c >= nC - 3 && r % 2 === 0) || (c === 0 && r === 2);
      const isBlank = ((r * 7 + c * 11) % 9 === 0);

      // Tile drop shadow
      noStroke();
      fill(0.02, 0.025, 0.022, 0.85);
      rect(tx + 2, ty + 4, tileW, tileH);

      // Top flap & bottom flap with subtle luminance step
      const halfH = tileH * 0.48;
      fill(0.115, 0.125, 0.120);
      rect(tx, ty, tileW, halfH);
      fill(0.092, 0.100, 0.096);
      rect(tx, ty + halfH + 3, tileW, tileH - halfH - 3);

      // Procedural split-flap glyph bars (architectural tabular numerals/blocks)
      if (!isBlank) {
        const inkR = isAmber ? 0.878 : 0.918;
        const inkG = isAmber ? 0.659 : 0.902;
        const inkB = isAmber ? 0.180 : 0.863;
        const kind = floor((r * 5 + c * 3 + wave * 3.0) % 5);
        const gx = tx + tileW * 0.22;
        const gw = tileW * 0.56;
        const gy = ty + tileH * 0.18;
        const gh = tileH * 0.64;
        const st = max(4, tileW * 0.14);

        fill(inkR, inkG, inkB, 0.94);
        if (kind === 0) {
          // '0' / 'O' frame
          rect(gx, gy, gw, st);
          rect(gx, gy + gh - st, gw, st);
          rect(gx, gy, st, gh);
          rect(gx + gw - st, gy, st, gh);
        } else if (kind === 1) {
          // '1' / pillar
          rect(gx + gw * 0.38, gy, st, gh);
          rect(gx + gw * 0.15, gy, gw * 0.35, st);
        } else if (kind === 2) {
          // 'E' / '3' bars
          rect(gx, gy, gw, st);
          rect(gx, gy + gh * 0.44, gw * 0.82, st);
          rect(gx, gy + gh - st, gw, st);
          rect(gx + gw - st, gy, st, gh);
        } else if (kind === 3) {
          // 'H' / 'A' gate
          rect(gx, gy, st, gh);
          rect(gx + gw - st, gy, st, gh);
          rect(gx, gy + gh * 0.44, gw, st);
        } else {
          // '7' / corner
          rect(gx, gy, gw, st);
          rect(gx + gw - st, gy, st, gh);
        }
      }

      // Signature Solari horizontal split-line across middle of flap
      fill(0.03, 0.035, 0.032, 0.96);
      rect(tx - 1, ty + halfH, tileW + 2, 3);

      // Left & right hinge pins
      fill(0.45, 0.47, 0.44, 0.75);
      rect(tx - 2, ty + halfH - 2, 4, 7);
      rect(tx + tileW - 2, ty + halfH - 2, 4, 7);
    }
  }
}
