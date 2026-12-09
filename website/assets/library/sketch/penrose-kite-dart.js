// Penrose Kite Dart - Infinite Library (Sketch 2D)
param("depth", 4, 3, 5);
param("arcWidth", 0.14, 0.05, 0.24);
param("contrast", 0.75, 0.3, 1.0);
param("pulse", 0.15, 0.0, 0.5);

function draw(t) {
  // Deep slate granite ground (#3B3E42)
  background(0.231, 0.243, 0.259);
  const w = width;
  const h = height;
  const cx = w * 0.5;
  const cy = h * 0.5;
  const phi = (1.0 + sqrt(5.0)) * 0.5;
  const invPhi = 1.0 / phi;

  // Build 10-fold sun wheel of Robinson triangles (type 0 = half-kite, type 1 = half-dart)
  let tris = [];
  const R = w * 0.62;
  for (let i = 0; i < 10; i++) {
    const a1 = (i * PI) / 5.0;
    const a2 = ((i + 1) * PI) / 5.0;
    const b = [cx + R * cos(a1), cy + R * sin(a1)];
    const c = [cx + R * cos(a2), cy + R * sin(a2)];
    if (i % 2 === 0) {
      tris.push([0, [cx, cy], c, b]);
    } else {
      tris.push([0, [cx, cy], b, c]);
    }
  }

  function lerpPt(p, q, s) {
    return [p[0] + (q[0] - p[0]) * s, p[1] + (q[1] - p[1]) * s];
  }

  const levels = floor(depth);
  for (let d = 0; d < levels; d++) {
    const next = [];
    for (let k = 0; k < tris.length; k++) {
      const tri = tris[k];
      const kind = tri[0];
      const A = tri[1];
      const B = tri[2];
      const C = tri[3];
      if (kind === 0) {
        // Subdivide half-kite (thin acute Robinson triangle)
        const P = lerpPt(A, B, invPhi);
        next.push([0, C, P, B]);
        next.push([1, P, C, A]);
      } else {
        // Subdivide half-dart (obtuse Robinson triangle)
        const Q = lerpPt(B, A, invPhi);
        const R2 = lerpPt(B, C, invPhi);
        next.push([1, R2, C, A]);
        next.push([0, Q, R2, B]);
        next.push([0, R2, Q, A]);
      }
    }
    tris = next;
  }

  // Draw granite facets & inlaid pale limestone Ammann matching arcs
  const breath = sin(t * 0.6) * pulse * 0.08;
  for (let k = 0; k < tris.length; k++) {
    const tri = tris[k];
    const kind = tri[0];
    const A = tri[1];
    const B = tri[2];
    const C = tri[3];

    // Subtle granite tonal variation per tile
    const dist = sqrt((A[0] - cx) * (A[0] - cx) + (A[1] - cy) * (A[1] - cy)) / R;
    const grain = ((k * 73) % 19) / 19.0 * 0.05;
    if (kind === 0) {
      const s = 0.34 + 0.08 * (1.0 - dist) * contrast + grain;
      fill(s, s + 0.01, s + 0.02, 0.98);
    } else {
      const s = 0.24 + 0.06 * (1.0 - dist) * contrast + grain;
      fill(s, s + 0.01, s + 0.02, 0.98);
    }
    stroke(0.16, 0.17, 0.19, 0.85);
    strokeWeight(1.1);
    beginShape();
    vertex(A[0], A[1]);
    vertex(B[0], B[1]);
    vertex(C[0], C[1]);
    endShape(CLOSE);

    // Inlaid limestone matching arc across each tile
    const e1 = lerpPt(A, B, 0.382 + breath);
    const e2 = lerpPt(A, C, 0.382 + breath);
    const e3 = lerpPt(B, C, 0.618 - breath);
    noFill();
    stroke(0.843, 0.847, 0.831, 0.86);
    strokeWeight(max(1.2, w * arcWidth * 0.022));
    if (kind === 0) {
      const mid = lerpPt(e1, e2, 0.5);
      const ctrl = lerpPt(A, mid, 1.18);
      line(e1[0], e1[1], ctrl[0], ctrl[1]);
      line(ctrl[0], ctrl[1], e2[0], e2[1]);
    } else {
      const mid = lerpPt(e1, e3, 0.5);
      const ctrl = lerpPt(B, mid, 1.12);
      line(e1[0], e1[1], ctrl[0], ctrl[1]);
      line(ctrl[0], ctrl[1], e3[0], e3[1]);
    }
  }

  // Subtle architectural border framing
  noFill();
  stroke(0.843, 0.847, 0.831, 0.35);
  strokeWeight(2.0);
  rect(w * 0.04, h * 0.04, w * 0.92, h * 0.92);
}
