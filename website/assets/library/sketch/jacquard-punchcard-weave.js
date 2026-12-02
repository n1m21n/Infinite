// Jacquard Punchcard Weave - Infinite Library (Sketch 2D)
param("cards", 7, 4, 12);
param("columns", 20, 12, 32);
param("phase", 0.28, 0.0, 1.0);
param("tension", 0.65, 0.2, 1.0);

function draw(t) {
  // Deep loom-shed charcoal ground (#181715)
  background(0.094, 0.090, 0.082);
  const w = width;
  const h = height;
  const margin = min(w, h) * 0.065;
  const nCards = floor(cards);
  const nCols = floor(columns);
  const ph = t * 0.22 + phase * TAU;

  // Left half: Interlaced brocade textile field
  const texX = margin;
  const texY = margin;
  const texW = (w - margin * 2) * 0.48;
  const texH = h - margin * 2;
  const warpN = 28;
  const weftN = 36;
  const ww = texW / warpN;
  const wh = texH / weftN;

  noStroke();
  fill(0.145, 0.125, 0.105);
  rect(texX - 4, texY - 4, texW + 8, texH + 8);

  for (let r = 0; r < weftN; r++) {
    for (let c = 0; c < warpN; c++) {
      const bit = ((r * 7 + c * 3 + floor(sin(r * 0.45 + ph) * 3)) % 5 + 5) % 5;
      const isWarp = (bit < 2) || ((r + c) % 7 === 0);
      const x = texX + c * ww;
      const y = texY + r * wh;
      const shade = 0.88 + 0.12 * sin(c * 0.8 + r * 0.5);
      if (isWarp) {
        // Madder crimson & ochre warp threads
        if (c % 6 === 0) {
          fill(0.761 * shade, 0.565 * shade, 0.275 * shade);
        } else {
          fill(0.549 * shade, 0.204 * shade, 0.169 * shade);
        }
        rect(x + ww * 0.14, y, ww * 0.72, wh + 0.6);
      } else {
        // Raw linen & indigo weft threads
        if (r % 5 === 0) {
          fill(0.122 * shade, 0.212 * shade, 0.329 * shade);
        } else {
          fill(0.808 * shade, 0.753 * shade, 0.647 * shade);
        }
        rect(x, y + wh * 0.16, ww + 0.6, wh * 0.68);
      }
    }
  }

  // Right half: Linked Manila Jacquard Punchcards (#C8B99F)
  const cardX = texX + texW + margin * 0.45;
  const cardW = w - margin - cardX;
  const cardGap = 10;
  const cardH = (texH - cardGap * (nCards - 1)) / nCards;

  for (let k = 0; k < nCards; k++) {
    const cy = texY + k * (cardH + cardGap);
    // Card body with subtle bevel shadow
    noStroke();
    fill(0.06, 0.055, 0.05, 0.55);
    rect(cardX + 4, cy + 4, cardW, cardH);
    fill(0.784, 0.725, 0.624);
    rect(cardX, cy, cardW, cardH);

    // Card top & bottom lacing rule
    stroke(0.32, 0.28, 0.23, 0.45);
    strokeWeight(1.2);
    line(cardX + 10, cy + 8, cardX + cardW - 10, cy + 8);
    line(cardX + 10, cy + cardH - 8, cardX + cardW - 10, cy + cardH - 8);

    // Guide peg holes on left & right margins
    noStroke();
    fill(0.11, 0.10, 0.09);
    circle(cardX + 16, cy + cardH * 0.5, 6.5);
    circle(cardX + cardW - 16, cy + cardH * 0.5, 6.5);

    // Binary perforation matrix (4 rows x nCols)
    const padX = 32;
    const padY = 18;
    const matW = cardW - padX * 2;
    const matH = cardH - padY * 2;
    const rows = 4;
    const cw = matW / nCols;
    const rh = matH / rows;
    const holeR = min(cw, rh) * 0.30 * tension;

    for (let r = 0; r < rows; r++) {
      for (let c = 0; c < nCols; c++) {
        const idx = k * 31 + r * 13 + c * 5;
        const v = sin(idx * 1.73 + ph * 0.4) * 0.5 + 0.5;
        const hx = cardX + padX + (c + 0.5) * cw;
        const hy = cy + padY + (r + 0.5) * rh;
        if (v > 0.42) {
          fill(0.094, 0.090, 0.082);
          circle(hx, hy, holeR);
        } else {
          fill(0.66, 0.60, 0.50, 0.55);
          circle(hx, hy, holeR * 0.45);
        }
      }
    }
  }

  // Brass armature lacing stitches between cards
  stroke(0.78, 0.64, 0.36, 0.75);
  strokeWeight(1.6);
  for (let k = 0; k < nCards - 1; k++) {
    const y0 = texY + k * (cardH + cardGap) + cardH - 6;
    const y1 = y0 + cardGap + 12;
    line(cardX + 24, y0, cardX + 24, y1);
    line(cardX + cardW - 24, y0, cardX + cardW - 24, y1);
  }
}