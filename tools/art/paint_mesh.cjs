// Orthographic mesh baker shared by melee subjects. The painter supplies
// a view and lighting function and shades the visible samples by material.
const { min, max, floor, round, hypot } = Math;
const mix = (a, b, t) => a + (b - a) * t;
const sub = (a, b) => a.map((u, i) => u - b[i]),
  unit = (a) => a.map((x) => x / (hypot(...a) || 1)),
  cross = ([a, b, c], [x, y, z]) => [b * z - c * y, c * x - a * z, a * y - b * x],
  plus = (a, b, k = 1) => a.map((u, i) => u + b[i] * k);

function mesh(pts, faces) {
  for (let f of faces) {
    let [a, b, c] = f.map((i) => pts[i]),
      n = unit(cross(sub(b.p, a.p), sub(c.p, a.p)));
    for (let p of [a, b, c]) p.n = plus(p.n, n);
    f.n = n;
  }
  pts.forEach((p) => (p.n = unit(p.n)));
  return { pts, faces };
}

function rasterize({ pts, faces }, project, shade, S, N) {
  const C = N * N, mid = N / 2;
  let depth = new Float32Array(C).fill(-20),
    ids = new Uint8Array(C),
    light = new Float32Array(C),
    dist = new Float32Array(C),
    side = new Float32Array(C);
  const vertices = pts.map(({ p, n, kind }) => {
    let [x, y, z] = project(p),
      normal = project(n);
    return { x: mid + x * S, y: mid + y * S, z, k: kind, f: p[0], l: shade(normal), rim: normal[2] };
  });
  for (let face of faces) {
    let [a, b, d] = face.map((i) => vertices[i]),
      f = project(face.n);
    if (f[2] <= 1e-7) continue;
    let x0 = max(0, floor(min(a.x, b.x, d.x))),
      x1 = min(N - 1, round(max(a.x, b.x, d.x))),
      y0 = max(0, floor(min(a.y, b.y, d.y))),
      y1 = min(N - 1, round(max(a.y, b.y, d.y)));
    const bx = b.x - a.x,
      by = b.y - a.y,
      dx = d.x - a.x,
      dy = d.y - a.y,
      inv = 1 / (bx * dy - by * dx),
      flat = shade(f);
    for (let y = y0; y <= y1; y++)
      for (let x = x0; x <= x1; x++) {
        let u = ((x - a.x) * dy - (y - a.y) * dx) * inv,
          v = ((y - a.y) * bx - (x - a.x) * by) * inv,
          w = 1 - u - v;
        if (u < 0 || v < 0 || w < 0) continue;
        let i = y * N + x,
          z = w * a.z + u * b.z + v * d.z;
        if (z < depth[i]) continue;
        depth[i] = z;
        ids[i] = a.k;
        dist[i] = a.f * w + b.f * u + d.f * v;
        side[i] = a.rim * w + b.rim * u + d.rim * v;
        light[i] = mix(a.l * w + b.l * u + d.l * v, flat, 0.43);
      }
  }
  return { depth, ids, light, dist, side };
}

module.exports = { sub, unit, cross, plus, mesh, rasterize };
