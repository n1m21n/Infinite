// Fuller Geodesic Icosasphere 3D - Infinite Library (Sketch 3D)
param("radius", 1.15, 0.6, 1.8);
param("strut", 0.032, 0.015, 0.07);
param("spin", 0.25, 0.0, 1.0);

function norm3(v) {
  const l = sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]) || 1.0;
  return [v[0] / l, v[1] / l, v[2] / l];
}

function mid3(a, b) {
  return norm3([(a[0] + b[0]) * 0.5, (a[1] + b[1]) * 0.5, (a[2] + b[2]) * 0.5]);
}

function drawStrut(a, b, r, thick) {
  const p0 = [a[0] * r, a[1] * r, a[2] * r];
  const p1 = [b[0] * r, b[1] * r, b[2] * r];
  const mx = (p0[0] + p1[0]) * 0.5;
  const my = (p0[1] + p1[1]) * 0.5;
  const mz = (p0[2] + p1[2]) * 0.5;
  const dx = p1[0] - p0[0];
  const dy = p1[1] - p0[1];
  const dz = p1[2] - p0[2];
  const len = sqrt(dx * dx + dy * dy + dz * dz);
  const yaw = atan2(dx, dz);
  const pitch = atan2(dy, sqrt(dx * dx + dz * dz));

  push();
  translate(mx, my, mz);
  rotateY(yaw);
  rotateX(-pitch);
  fill(0.84, 0.87, 0.90);
  box(thick, thick, len);
  pop();
}

function draw(t) {
  push();
  rotateX(0.32 + 0.06 * sin(t * 0.4));
  rotateY(0.45 + t * spin * 0.35);

  // Dark slate architectural plinth
  push();
  translate(0, -radius - 0.16, 0);
  fill(0.11, 0.13, 0.16);
  cylinder(radius * 1.15, 0.08, 36);
  pop();

  // Golden-ratio icosahedron
  const phi = (1.0 + sqrt(5.0)) * 0.5;
  const rawV = [
    [-1, phi, 0], [1, phi, 0], [-1, -phi, 0], [1, -phi, 0],
    [0, -1, phi], [0, 1, phi], [0, -1, -phi], [0, 1, -phi],
    [phi, 0, -1], [phi, 0, 1], [-phi, 0, -1], [-phi, 0, 1]
  ].map(norm3);

  const faces = [
    [0, 11, 5], [0, 5, 1], [0, 1, 7], [0, 7, 10], [0, 10, 11],
    [1, 5, 9], [5, 11, 4], [11, 10, 2], [10, 7, 6], [7, 1, 8],
    [3, 9, 4], [3, 4, 2], [3, 2, 6], [3, 6, 8], [3, 8, 9],
    [4, 9, 5], [2, 4, 11], [6, 2, 10], [8, 6, 7], [9, 8, 1]
  ];

  // Subdivide each face once (frequency-2 geodesic) and draw struts
  const edgeSet = {};
  const hubSet = {};
  function addEdge(a, b) {
    const ka = a.map(x => Math.round(x * 1000)).join(",");
    const kb = b.map(x => Math.round(x * 1000)).join(",");
    const key = ka < kb ? ka + "|" + kb : kb + "|" + ka;
    if (!edgeSet[key]) {
      edgeSet[key] = true;
      drawStrut(a, b, radius, strut);
    }
    hubSet[ka] = a;
    hubSet[kb] = b;
  }

  for (let f = 0; f < faces.length; f++) {
    const v0 = rawV[faces[f][0]];
    const v1 = rawV[faces[f][1]];
    const v2 = rawV[faces[f][2]];
    const m01 = mid3(v0, v1);
    const m12 = mid3(v1, v2);
    const m20 = mid3(v2, v0);

    addEdge(v0, m01); addEdge(m01, m20); addEdge(m20, v0);
    addEdge(v1, m12); addEdge(m12, m01); addEdge(m01, v1);
    addEdge(v2, m20); addEdge(m20, m12); addEdge(m12, v2);
    addEdge(m01, m12); addEdge(m12, m20); addEdge(m20, m01);
  }

  // Vertex gusset hubs
  const hubKeys = Object.keys(hubSet);
  for (let i = 0; i < hubKeys.length; i++) {
    const p = hubSet[hubKeys[i]];
    push();
    translate(p[0] * radius, p[1] * radius, p[2] * radius);
    fill(0.58, 0.64, 0.70);
    sphere(strut * 1.15, 8);
    pop();
  }

  // Inner suspended brass-anodized tension ring
  push();
  rotateX(0.35 + 0.12 * sin(t * 0.7));
  rotateZ(0.25);
  fill(0.788, 0.588, 0.231);
  torus(radius * 0.48, strut * 1.1, 24, 10);
  pop();

  pop();
}
