// Anni Albers Jacquard Weave - Infinite Library (Sketch 2D)
param("warpCols", 16, 8, 28);
param("weftRows", 18, 10, 32);
param("threadDensity", 6, 3, 10);
param("shift", 0.25, 0.0, 1.0);

function draw(t) {
  const w = width;
  const h = height;
  // Unbleached raw linen ground (#EAE3D2)
  background(0.918, 0.890, 0.824);

  const margin = w * 0.075;
  const gw = w - margin * 2;
  const gh = h - margin * 2;
  const cols = Math.floor(warpCols);
  const rows = Math.floor(weftRows);
  const cw = gw / cols;
  const rh = gh / rows;
  const td = Math.floor(threadDensity);

  // Subtle linen warp hairlines across full loom width
  strokeWeight(0.8);
  stroke(0.76, 0.72, 0.64, 0.45);
  for (let i = 0; i <= cols * 2; i++) {
    const x = margin + (i / (cols * 2)) * gw;
    line(x, margin * 0.7, x, h - margin * 0.7);
  }

  // Palette: Charcoal, Terracotta, Cobalt, Ochre, Warm Bone
  const pal = [
    [0.137, 0.133, 0.125],
    [0.722, 0.290, 0.180],
    [0.173, 0.294, 0.431],
    [0.784, 0.608, 0.235],
    [0.867, 0.831, 0.749],
  ];

  // Deterministic Bauhaus Jacquard punchcard draft
  const phase = floor(t * shift * 2.0);
  for (let r = 0; r < rows; r++) {
    for (let c = 0; c < cols; c++) {
      // Rhythmic asymmetric block rule
      const band = floor(r / 3);
      const cellHash = (c * 7 + r * 11 + band * 5 + phase) % 13;
      const isWarp = ((c + r * 2 + band) % 5) !== 0;
      const pid = (cellHash % 5);
      const col = pal[pid];

      const x0 = margin + c * cw;
      const y0 = margin + r * rh;

      // Leave deliberate negative-space linen cells
      if (cellHash === 0 || cellHash === 8) {
        continue;
      }

      // Base woven block
      noStroke();
      fill(col[0], col[1], col[2], 0.94);
      rect(x0 + 1.5, y0 + 1.5, cw - 3.0, rh - 3.0);

      // Fine thread-crossing micro-detail (warp vertical vs weft horizontal)
      strokeWeight(1.4);
      if (isWarp) {
        stroke(0.95, 0.93, 0.88, 0.28);
        for (let k = 1; k < td; k++) {
          const tx = x0 + (k / td) * cw;
          line(tx, y0 + 2.0, tx, y0 + rh - 2.0);
        }
      } else {
        stroke(0.10, 0.09, 0.08, 0.24);
        for (let k = 1; k < td; k++) {
          const ty = y0 + (k / td) * rh;
          line(x0 + 2.0, ty, x0 + cw - 2.0, ty);
        }
      }
    }
  }

  // Selvage border bars (top & bottom woven anchor bands)
  noStroke();
  fill(0.137, 0.133, 0.125, 0.92);
  rect(margin, margin * 0.68, gw, margin * 0.14);
  rect(margin, h - margin * 0.82, gw, margin * 0.14);
}