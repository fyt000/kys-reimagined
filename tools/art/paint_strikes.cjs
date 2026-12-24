// Offline painter for tools.art.pack_strikes. No game-time mesh generation.
const { createCanvas: canvas } = require("@napi-rs/canvas");
const { writeFileSync } = require("node:fs");
const { join } = require("node:path");
const { dot } = require("./paint_brushes.cjs");
const PI = Math.PI,
  TAU = 2 * PI,
  rad = PI / 180,
  { abs, sin, cos, sqrt, pow, min, max, floor, round, hypot } = Math;
const clamp = (x) => min(1, max(0, x)),
  mix = (a, b, t) => a + (b - a) * t,
  smooth = (a, b, x) => {
    const t = clamp((x - a) / (b - a));
    return t * t * (3 - 2 * t);
  };
function random(seed) {
  return () => (seed = (Math.imul(seed, 1664525) + 1013904223) >>> 0) / 4294967296;
}
const sub = (a, b) => a.map((u, i) => u - b[i]),
  unit = (a) => a.map((x) => x / (hypot(...a) || 1)),
  cross = ([a, b, c], [x, y, z]) => [b * z - c * y, c * x - a * z, a * y - b * x],
  plus = (a, b, k = 1) => a.map((u, i) => u + b[i] * k);
const elev = 0.5,
  up = sqrt(1 - elev * elev);
function camera(angle) {
  const s = sin(angle * rad),
    c = cos(angle * rad);
  return ([x, y, z]) => [x * c - y * s, (x * s + y * c) * elev - z * up, (x * s + y * c) * up + z * elev];
}
// Each loft is a series of elliptical cross sections in strike space.
// X goes forward, Z always points up. The camera never rolls.
function hand(pose) {
  let pts = [],
    faces = [];
  function loft(sections, axis, kind, power = 0.78, steps = 14) {
    let base = pts.length;
    sections.forEach((q, i) => {
      const p = q.slice(0, 3),
        dir = unit(
          sub(sections[min(i + 1, sections.length - 1)].slice(0, 3), sections[max(0, i - 1)].slice(0, 3)),
        );
      let v = unit(cross(axis, dir)),
        w = cross(dir, v);
      const shape = (t) => Math.sign(t) * pow(abs(t), power);
      for (let j = 0; j < steps; j++) {
        const a = (j * TAU) / steps,
          pt = plus(plus(p, v, q[3] * shape(cos(a))), w, q[4] * shape(sin(a)));
        pts.push({ p: pt, n: [0, 0, 0], kind });
        if (i) {
          const t = base + i * steps + j,
            r = base + i * steps + ((j + 1) % steps);
          faces.push([t - steps, r - steps, t], [t, r - steps, r]);
        }
      }
    });
  }
  const Z = [0, 0, 1],
    Y = [0, 1, 0];
  if (pose === "fist") {
    loft(
      [
        [-1.75, 0, -0.04, 0.24, 0.32],
        [-1.13, 0, 0, 0.37, 0.55],
        [-0.76, 0.01, 0, 0.4, 0.59],
        [-0.47, 0, 0.01, 0.49, 0.69],
        [-0.14, 0.015, 0.025, 0.53, 0.81],
        [0.23, 0.027, 0.04, 0.468, 0.867],
        [0.55, 0.052, 0.095, 0.415, 0.786],
        [0.68, 0.045, 0.12, 0.35, 0.65],
        [0.71, 0.02, 0.12, 0, 0],
      ],
      Z,
      0,
      0.8,
      20,
    );
    for (let i = 0; i < 4; i++) {
      const z = [0.701, 0.23, -0.228, -0.643][i],
        x = [0.92, 1, 0.935, 0.795][i],
        r = [0.241, 0.249, 0.233, 0.2][i];
      loft(
        [
          [-0.53, 0.34, z * 0.75, 0.01, 0.018],
          [-0.23, 0.392, z * 0.9, 0.13, r * 0.78],
          [0.285, 0.409, z, 0.188, r * 0.93],
          [x - 0.3, 0.378, z, 0.246, r * 0.984],
          [x - 0.12, 0.29, z + 0.012, 0.225, r * 1.02],
          [x - 0.061, 0.113, z + 0.009, 0.173, r * 0.99],
          [x - 0.062, -0.196, z - 0.01, 0.16, r * 0.94],
          [x - 0.112, -0.403, z - 0.029, 0.183, r * 0.93],
          [x - 0.23, -0.512, z - 0.044, 0.175, r * 0.91],
          [x - 0.48, -0.534, z - 0.043, 0.148, r * 0.85],
          [x - 0.62, -0.456, z - 0.04, 0.163, r * 0.8],
          [x - 0.68, -0.298, z - 0.039, 0.115, r * 0.72],
          [x - 0.65, -0.166, z - 0.04, 0, 0],
        ],
        Z,
        i + 1,
        0.68,
        16,
      );
    }
    loft(
      [
        [-0.93, -0.065, 0.3, 0, 0],
        [-0.665, -0.181, 0.355, 0.235, 0.23],
        [-0.4, -0.28, 0.55, 0.305, 0.28],
        [-0.192, -0.348, 0.779, 0.273, 0.247],
        [0.06, -0.423, 0.888, 0.242, 0.225],
        [0.257, -0.565, 0.816, 0.227, 0.208],
        [0.44, -0.676, 0.641, 0.215, 0.2],
        [0.538, -0.719, 0.517, 0.198, 0.179],
        [0.594, -0.735, 0.391, 0.202, 0.174],
        [0.663, -0.739, 0.205, 0.164, 0.143],
        [0.649, -0.733, 0.13, 0.124, 0.094],
        [0.639, -0.73, 0.094, 0, 0],
      ],
      Y,
      5,
      0.82,
      16,
    );
  } else {
    loft(
      [
        [-1.88, 0, -0.55, 0.24, 0.22],
        [-1.22, 0, -0.505, 0.34, 0.32],
        [-0.76, 0, -0.48, 0.378, 0.33],
        [-0.46, 0, -0.465, 0.425, 0.355],
        [-0.214, 0, -0.426, 0.48, 0.37],
        [0.03, 0, -0.301, 0.548, 0.379],
        [0.106, 0, -0.066, 0.612, 0.31],
        [0.08, 0, 0.238, 0.653, 0.242],
        [0.02, 0.01, 0.524, 0.647, 0.205],
        [-0.017, 0.02, 0.642, 0.556, 0.14],
        [-0.02, 0.02, 0.694, 0, 0],
      ].map(([x, y, z, w, h]) => [x, y, z, h, w]),
      Y,
      0,
      0.84,
      22,
    );
    for (let i = 0; i < 4; i++) {
      let y = [-0.49, -0.161, 0.163, 0.474][i],
        h = [1.58, 1.727, 1.642, 1.369][i],
        r = [0.169, 0.174, 0.161, 0.14][i],
        f = [-0.034, -0.014, 0.008, 0.052][i];
      let finger = [
        [0.0, 0.23, 0.06, 0.03],
        [0.07, 0.43, 0.79, 0.89],
        [0.16, 0.558, 1, 1],
        [0.3, 0.69, 0.92, 0.94],
        [0.49, 0.838, 0.872, 0.925],
        [0.54, 0.862, 0.86, 0.9],
        [0.72, 0.929, 0.75, 0.79],
        [0.78, 0.94, 0.755, 0.8],
        [0.9, 0.97, 0.687, 0.73],
        [0.958, 0.99, 0.56, 0.61],
        [0.99, 1, 0.32, 0.37],
        [1, 1, 0, 0],
      ];
      if (pose === "pluck" && i === 0) {
        // The index bends back toward the raised thumb to pinch a plum stem.
        loft(
          finger.map(([t, b, u, v]) => [
            0.04 + 0.79 * (1 - cos(t * 3.18)) / 2,
            y - 0.09 * t,
            0.29 + 0.54 * sin(t * 3.18) + 0.21 * t,
            r * u,
            r * v,
          ]),
          Y,
          i + 1,
        );
        continue;
      }
      if (pose === "grasp") {
        // Bend each phalanx over a vortex. Shorter outer fingers cup its edges.
        const reach = (h - 0.29) * 0.86;
        loft(
          finger.map(([t, b, u, v]) => [
            0.02 + reach * (1 - cos(t * 2.86)) * 0.52,
            y + f * t * 2.7,
            0.295 + reach * (sin(t * 2.86) * 0.47 - 0.14 * t * t),
            r * u,
            r * v,
          ]),
          Y,
          i + 1,
          0.82,
          16,
        );
        continue;
      }
      // Fan the fingers for the radiating palms. The poisoned palm hooks
      // forward, while the silk palm leads with the index and middle fingers.
      const spread = pose === "fan" ? 0.72 : pose === "hook" ? 0.53 : pose === "pluck" ? 0.38 : 0;
      const curl = pose === "hook" ? 0.48 : pose === "flow" ? 0.09 * i : pose === "pluck" ? 0.14 * (i - 1) : 0;
      loft(
        finger.map(([t, b, u, v]) => [
          0.115 - 0.625 * t + 0.464 * t * t - 0.03 * b + 0.041 * (i - 1) * t + (0.054 + curl) * t ** 3,
          y * (0.86 + 0.14 * min(1, t * 5) + spread * t ** 1.5) + f * t + (pose === "flow" ? .32 * t * t : 0),
          0.29 + (h - 0.29) * t - curl * t ** 3,
          r * u,
          r * v,
        ]),
        Y,
        i + 1,
        0.87,
        14,
      );
    }
    // Thumb web curves in from the index, above the fleshy heel.
    loft(
      [
        [0.027, -0.414, -0.233, 0, 0],
        [0.071, -0.482, -0.071, 0.164, 0.197],
        [0.074, -0.556, 0.059, 0.17, 0.171],
        [0.034, -0.586, 0.192, 0.135, 0.114],
        [0.016, -0.571, 0.346, 0.084, 0.071],
        [0.009, -0.56, 0.433, 0, 0],
      ],
      Y,
      0,
      0.87,
      14,
    );
    if (pose === "pluck")
      loft(
        [
          [-0.36, -0.12, -0.42, 0, 0],
          [-0.12, -0.28, -0.34, 0.22, 0.22],
          [0.16, -0.43, -0.26, 0.27, 0.25],
          [0.43, -0.56, -0.18, 0.21, 0.2],
          [0.68, -0.62, -0.03, 0.17, 0.16],
          [0.78, -0.61, 0.14, 0.16, 0.15],
          [0.82, -0.59, 0.31, 0.12, 0.12],
          [0.82, -0.58, 0.41, 0, 0],
        ],
        Y,
        5,
      );
    else if (pose === "grasp")
      loft(
        [
          [-0.39, -0.17, -0.46, 0, 0],
          [-0.09, -0.25, -0.38, 0.25, 0.24],
          [0.21, -0.47, -0.29, 0.26, 0.237],
          [0.49, -0.671, -0.235, 0.18, 0.19],
          [0.76, -0.69, -0.2, 0.163, 0.176],
          [0.92, -0.55, -0.18, 0.14, 0.142],
          [1.05, -0.4, -0.14, 0.122, 0.117],
          [1.07, -0.34, -0.11, 0, 0],
        ],
        Z,
        5,
        0.78,
        16,
      );
    else
      loft(
        [
          [-0.359, -0.123, -0.421, 0, 0],
          [-0.146, -0.229, -0.34, 0.212, 0.217],
          [0.128, -0.272, -0.292, 0.284, 0.279],
          [0.226, -0.465, -0.143, 0.253, 0.218],
          [0.218, -0.656, -0.008, 0.191, 0.193],
          [0.168, -0.811, 0.123, 0.179, 0.168],
          [0.144, -0.882, 0.209, 0.163, 0.162],
          [0.113, -0.947, 0.345, 0.144, 0.153],
          [0.101, -0.976, 0.476, 0.139, 0.133],
          [0.103, -0.98, 0.536, 0.115, 0.094],
          [0.104, -0.981, 0.584, 0, 0],
        ],
        Z,
        5,
        0.87,
        16,
      );
  }
  for (let f of faces) {
    let [a, b, c] = f.map((i) => pts[i]),
      n = unit(cross(sub(b.p, a.p), sub(c.p, a.p)));
    for (let p of [a, b, c]) p.n = plus(p.n, n);
    f.n = n;
  }
  pts.forEach((p) => (p.n = unit(p.n)));
  return { pts, faces };
}

// Paint a view once, then reuse it throughout a strike.
const colors = [
  [42, 13, 4],
  [86, 29, 6],
  [139, 54, 7],
  [187, 83, 9],
  [227, 126, 17],
  [255, 173, 34],
  [255, 210, 78],
  [255, 234, 139],
  [255, 248, 197],
  [255, 255, 238],
];
const gold = Array.from({ length: 256 }, (_, i) => {
  let t = (i / 255) * (colors.length - 1),
    j = min(8, floor(t));
  return colors[j].map((x, h) => round(mix(x, colors[j + 1][h], t - j)));
});
function grain(x, y) {
  let k = (Math.imul(x, 374761393) + Math.imul(y, 668265263)) | 0;
  k = Math.imul(k ^ (k >>> 13), 1274126177);
  return ((k ^ (k >>> 16)) >>> 0) / 4294967296 - 0.5;
}
function noise(x, y) {
  let a = floor(x),
    b = floor(y),
    u = x - a,
    v = y - b;
  return mix(mix(grain(a, b), grain(a + 1, b), u), mix(grain(a, b + 1), grain(a + 1, b + 1), u), v);
}

const bell = (x) => 1 / (1 + x * x);
function folds(y, z, f, id) {
  let pad = (a, b, u, v) => bell(((y - a) / u) ** 2 + ((z - b) / v) ** 2);
  let line = (d, w = 0.014) => -0.3 * bell(d / w) + 0.23 * bell((d - 0.026) / 0.018);
  if (id === 0) {
    if (f > 0) {
      let thenar = y + 0.049 + 0.67 * (z + 0.4) ** 2 - 0.15 * z;
      return (
        0.21 * pad(-0.357, -0.271, 0.276, 0.34) +
        0.129 * pad(0.37, -0.232, 0.156, 0.41) -
        0.213 * pad(0.025, 0.029, 0.4, 0.27) +
        line(thenar) * bell((z + 0.15) / 0.34) +
        line(z - 0.297 + 0.26 * y + 0.35 * y * y) * bell((y - 0.205) / 0.32) +
        line(z - 0.079 + 0.207 * y - 0.11 * y * y) * bell((y - 0.02) / 0.37) +
        0.15 * pad(0.11, 0.41, 0.55, 0.145)
      );
    }
    return 0.074 * cos((19.1 * y) / (0.9 + 0.25 * z)) * bell((z - 0.26) / 0.31);
  }
  if (id === 5) return 0.205 * pad(-0.348, -0.318, 0.241, 0.253) + line(z - 0.256 - 0.44 * (y + 1.04)) * 0.45;
  let h = [0, 1.58, 1.727, 1.642, 1.369][id],
    v = (z - 0.29) / (h - 0.29);
  return (
    0.075 * cos(13 * v) + 0.58 * line(v - 0.538, 0.009) + 0.58 * line(v - 0.76, 0.009) + 0.16 * smooth(0.8, 1, v)
  );
}
function paint(model, pose, deg, S) {
  const open = pose !== "fist";
  const project = camera(deg),
    { pts, faces } = model,
    N = S * 4,
    C = N * N,
    mid = N / 2;
  let c = canvas(N, N),
    ctx = c.getContext("2d"),
    img = ctx.createImageData(N, N),
    data = img.data;
  let depth = new Float32Array(C).fill(-20),
    ids = new Uint8Array(C),
    light = new Float32Array(C),
    dist = new Float32Array(C),
    side = new Float32Array(C);
  const shade = (n) => {
    let [x, y, z] = n;
    let key = x * 0.46 - y * 0.38 + z * 0.84;
    let edge = pow(1 - clamp(z), 3);
    return (
      0.184 +
      0.33 * key +
      0.159 * max(0, -y) +
      0.42 * edge +
      0.16 * max(0, -x) * max(0, -y) +
      0.19 * pow(max(0, 0.16 * x - 0.87 * y + 0.47 * z), 12)
    );
  };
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
  const unitPx = max(1, round(S * 0.017)),
    wide = max(unitPx + 1, round(S * 0.048));
  for (let i = 0; i < C; i++) {
    let z = depth[i];
    if (z < -10) continue;
    let x = ((i % N) - mid) / S,
      y = (floor(i / N) - mid) / S,
      kind = ids[i],
      f = dist[i];
    const g = grain(i % N, floor(i / N)),
      a = x * 1.6 - y * 0.51,
      b = y + 0.25 * x;
    let fiber =
      noise(a * 10, b * 81) * 0.085 + noise(a * 39, b * 160) * 0.06 + noise(a * 6, b * 23) * 0.102 + g * 0.041;
    let lateral = -sin(deg * rad) * x + cos(deg * rad) * (y * elev + z * up),
      height = z * elev - y * up;
    let t = light[i],
      edge = 0,
      crease = 0,
      ao = 0,
      cut = 0;
    for (let h of [1, -1, N, -N]) {
      let j = i + h * unitPx,
        d = z - depth[j],
        e = z - depth[i + h * wide];
      edge = max(edge, smooth(0.033, 0.16, d));
      crease = max(crease, smooth(0.055, 0.21, -d));
      ao = max(ao, smooth(0.045, 0.35, -e));
      cut = max(cut, smooth(0.12, 0.55, e));
    }
    let fade = smooth(-1.54, -0.46, f + fiber * 2.95),
      leading = open ? smooth(0.01, 0.45, f) : smooth(0.49, 1.105, f);
    let knuckle = kind > 0 && kind < 5 ? 1 : 0.42;
    t += -0.215 + 0.218 * smooth(-0.66, 0.71, f) + 0.096 * leading * knuckle - 0.21 * ao - 0.31 * crease;
    if (pose === "grasp") t += 0.09 + 0.08 * cos(15 * height);
    else if (open) t += folds(lateral, height, f, kind) + 0.089;
    else if (kind < 5) {
      let q = height / (0.937 + 0.179 * f);
      t +=
        0.11 * cos((q - 0.226) * 13.81) * smooth(0.06, 0.49, lateral) * bell((f - 0.29) / 0.513) + 0.052 * leading;
      if (kind > 0) t += 0.115 * bell((lateral - 0.355) / 0.089) * leading;
    }
    t += fiber + 0.02 * noise(90 * x, 84 * y);
    t = mix(t, round(t * 10) / 10, 0.66);
    t += 0.112 * cut + 0.08 * pow(1 - clamp(side[i]), 3);
    t = mix(t, 0.9 + fiber + 0.09 * leading, edge * (0.68 + 0.32 * leading));
    t += 0.039 * leading - 0.13 * (1 - fade);
    const rgb = gold[round(clamp(t) * 255)];
    data[4 * i] = rgb[0];
    data[4 * i + 1] = rgb[1];
    data[4 * i + 2] = rgb[2];
    data[4 * i + 3] = round(fade * 255);
  }
  ctx.putImageData(img, 0, 0);
  return c;
}

// Narrow layers split apart at the ends like loose hairs on a brush.
function brush(ctx, path, width, seed, strength, hot = false) {
  let rnd = random(seed),
    steps = 40,
    xy = [],
    normal = [];
  for (let j = 0; j <= steps; j++) xy.push(path(j / steps));
  for (let j = 0; j <= steps; j++) {
    let a = xy[max(0, j - 1)],
      b = xy[min(j + 1, steps)],
      dx = b[0] - a[0],
      dy = b[1] - a[1],
      m = hypot(dx, dy) || 1;
    normal.push([-dy / m, dx / m]);
  }
  function strand(offset, thick, start, end, color, opacity, bend) {
    let first = floor(start * steps),
      last = round(end * steps);
    ctx.beginPath();
    for (let side of [-1, 1])
      for (let j = first; j <= last; j++) {
        let i = side == 1 ? last + first - j : j,
          p = xy[i],
          n = normal[i],
          t = (i - first) / (last - first),
          u = i / steps;
        let d =
          width *
          (offset * (0.12 + 0.88 * sin(PI * u)) +
            bend * (t - 0.5) +
            side * thick * pow(max(0, sin(PI * t)), 0.73) * (0.72 + 0.48 * rnd()) +
            0.048 * (rnd() - 0.5));
        ctx.lineTo(p[0] + n[0] * d, p[1] + n[1] * d);
      }
    ctx.closePath();
    ctx.fillStyle = color;
    ctx.globalAlpha = opacity * strength;
    ctx.fill();
  }
  ctx.save();
  strand(0, 0.6, 0.02, 1, "#9d3605", 0.33, 0);
  strand(0.045, 0.39, 0, 1, "#ee6c04", 0.55, 0.065);
  strand(0.074, 0.235, 0.06, 0.96, "#ffaf18", 0.79, -0.035);
  strand(0.152, 0.092, 0.14, 0.88, hot ? "#fffac6" : "#ffde62", 0.92, 0.08);
  let count = 24;
  for (let j = 0; j < count; j++) {
    let d = rnd() - 0.43,
      start = rnd() * 0.75,
      l = 0.08 + rnd() * 0.59;
    strand(
      d * (1.18 + rnd() * 0.72),
      0.008 + rnd() ** 3 * 0.079,
      start,
      min(1, start + l),
      ["#fffac0", "#ffcc43", "#e97504", "#ffd976", "#ffb627"][j % 5],
      0.22 + rnd() * 0.63,
      (rnd() - 0.45) * 0.32,
    );
  }
  strand(0.21, 0.022, 0.27, 0.99, "#fff8a7", 0.83, 0.21);
  strand(-0.5, 0.012, 0.13, 0.7, "#ffc154", 0.75, -0.16);
  ctx.restore();
}
function fleck(ctx, x, y, dx, dy, l, w, color) {
  const a = dx * l,
    b = dy * l,
    c = -dy * w,
    d = dx * w;
  ctx.fillStyle = color;
  ctx.beginPath();
  ctx.moveTo(x - a * 0.67, y - b * 0.67);
  ctx.lineTo(x + c, y + d);
  ctx.lineTo(x + a * 0.33, y + b * 0.33);
  ctx.lineTo(x - c * 0.5 - a * 0.19, y - d * 0.5 - b * 0.19);
  ctx.fill();
}

// Ramps are dark ink, body shadow, midtone, crest and white-hot glint.
// Each entry owns its pose, palette and brush vocabulary.
const styles = {
  241: ["fist", "ivory", "351d19 885236 ecb980 fff0c3 fffff7"],
  509: ["fist", "fractures", "360921 961322 f6370a ffb32b fff9db"],
  525: ["fist", "blossoms", "460f27 9b2d58 f57497 ffc4d5 fffffd"],
  661: ["fist", "spiral", "052131 036257 1fcfae 9effe3 f0fffe"],
  224: ["palm", "sun", "411905 9e4206 ffa10b ffdc58 fffff0"],
  281: ["hook", "venom", "17091f 392345 789722 d1fc21 f8ffba"],
  334: ["fan", "crystals", "04143c 163f91 159cfe 98f5ff ffffff"],
  346: ["fan", "sixSuns", "481009 b8380b ff8724 ffea73 fffff2"],
  441: ["pluck", "plum", "370f2c 95194a ed547c ffd4e2 fffffb"],
  501: ["flow", "mist", "150f3f 4f257f 955bf8 e4a6ff fff4ff"],
  513: ["palm", "iron", "330c06 8b2510 fc5a05 ffb512 fff7c0"],
  517: ["fan", "peaks", "34140b 884812 f1a522 ffea89 ffffff"],
  601: ["flow", "silk", "280314 761125 ec122a ff6941 ffe7cb"],
  589: ["grasp", "vortex", "140723 511569 9923ea ef8fff fffbff"],
  521: ["emblem", "scales", "09252e 0d706e 32c6bd 93f7e6 ffffff"],
  577: ["emblem", "feathers", "16201c 166046 57c091 d5f6dc ffffff"],
};
function tint(image, ramp, transparent) {
  const ctx = image.getContext("2d"),
    im = ctx.getImageData(0, 0, image.width, image.height),
    data = im.data;
  const colors = ramp.split(" ").map((rgb) => rgb.match(/../g).map((v) => parseInt(v, 16)));
  for (let i = 0; i < data.length; i += 4) {
    if (!data[i + 3]) continue;
    const t = 4 * clamp((0.33 * data[i] + 0.52 * data[i + 1] + 0.15 * data[i + 2]) / 255),
      index = min(3, floor(t));
    for (let j = 0; j < 3; j++) data[i + j] = round(mix(colors[index][j], colors[index + 1][j], t - index));
    if (transparent) data[i + 3] *= 0.51 + 0.49 * min(1, t / 3);
  }
  ctx.putImageData(im, 0, 0);
}
function bloom(ctx, x, y, r, alpha) {
  const g = ctx.createRadialGradient(x, y, 0, x, y, r);
  g.addColorStop(0, "#fff299");
  g.addColorStop(0.28, "#ffb41699");
  g.addColorStop(1, "#e8520000");
  ctx.save();
  ctx.globalCompositeOperation = "lighter";
  ctx.globalAlpha = alpha;
  ctx.fillStyle = g;
  ctx.fillRect(x - r, y - r, 2 * r, 2 * r);
  ctx.restore();
}
function petal(ctx, x, y, a, size) {
  ctx.save();
  ctx.translate(x, y);
  ctx.rotate(a);
  ctx.scale(size, size);
  ctx.fillStyle = "#d54e19";
  ctx.strokeStyle = "#fff5af";
  ctx.lineWidth = 0.14;
  ctx.beginPath();
  ctx.moveTo(0, 0);
  ctx.bezierCurveTo(0.84, -0.51, 0.96, -1.46, 0, -1.13);
  ctx.bezierCurveTo(-0.69, -1.55, -0.84, -0.44, 0, 0);
  ctx.fill();
  ctx.stroke();
  ctx.restore();
}
// The wake is a time strip aimed along +X. Only this layer turns in screen space.
function wake(style, frame) {
  const c = canvas(480, 336),
    ctx = c.getContext("2d"),
    time = frame / 9,
    R = random(420);
  ctx.translate(312, 168);
  ctx.scale(4, 4);
  const pulse = sin(time * PI);
  bloom(ctx, 0, 0, 24, 0.4);
  // Give each technique one dominant stroke at battle scale. The contact
  // edge is left open for the softer styles and the animal paintings.
  const length = 36 + 8 * pulse;
  function stroke(index, width, path, alpha = 0.9) {
    brush(ctx, path, width, 410 + index, alpha, index === 0);
  }
  function arc(index, radius, start, sweep, width) {
    stroke(index, width, (t) => [radius * cos(start + sweep * t), radius * sin(start + sweep * t)]);
  }
  switch (style) {
    case "fractures":
      // Seven short, broken shock lines with staggered reach.
      for (let i = 0; i < 7; i++) {
        const a = (i - 3) * 0.25, len = (i % 2 ? 31 : 42) + pulse * 5;
        stroke(i, i % 2 ? 2.6 : 4.6, (t) => {
          const kink = 3 * sin(PI * t) * Math.asin(sin(10 * t + i + 2 * time));
          return [-cos(a) * len * t, sin(a) * len * t + kink];
        });
      }
      break;
    case "iron":
      // A square hammering stroke with two compressed pressure bars.
      for (const j of [-1, 0, 1])
        stroke(j, 6, (t) => [-t * (length - 7 * abs(j)), j * 9]);
      for (let i = 0; i < 2; i++)
        stroke(i, 3, (t) => [17 + 6 * (i + pulse) - 5 * (2 * t - 1) ** 4, 39 * t - 19.5]);
      break;
    case "crystals":
    case "feathers":
      for (let i = -3; i <= 3; i++) {
        const a = i * 0.22, x = -15 + 0.7 * abs(i), y = 4.3 * i;
        if (style === "crystals") {
          const len = 34 + pulse * 6 - 5 * abs(i) - 7 * (i % 2 !== 0);
          fleck(ctx, x, y, cos(a), -sin(a), len, 3.8, "#ffbd32");
          fleck(ctx, x, y, cos(a), -sin(a), len, 1.4, "#fffedd");
        } else {
          stroke(i, 4, (t) => [-length * t * cos(a), sin(a) * length * t - 8 * sin(PI * t + time)]);
        }
      }
      break;
    case "spiral":
    case "vortex":
      // Outgoing corkscrew vs inward pull.
      for (let i = 0; i < 2; i++) {
        const phase = i * PI + time * (style === "spiral" ? 4 : -4);
        stroke(i, 5.5, (t) => {
          const a = 5.7 * t + phase, r = 6 + t * 20;
          return [(style === "spiral" ? -19 * t : 0) + r * cos(a), r * sin(a)];
        });
      }
      break;
    case "silk":
      for (const j of [-1, 1])
        stroke(j, j > 0 ? 8 : 4, (t) => [
          -(length + 4 * j) * t,
          j * 6 + (6 + 5 * t) * sin(7 * t - time * 3 + j * 0.8),
        ]);
      break;
    case "scales": {
      const spine = (t) => [-length * t, 9 * sin(6 * t - time * 4)];
      stroke(0, 6, spine);
      for (let i = 0; i < 5; i++) {
        const [x, y] = spine(0.36 + i * 0.14);
        stroke(i, 2.4, (t) => [x - 5 * sin(PI * t), y + (t - 0.5) * (15 - i * 2)]);
      }
      break;
    }
    case "mist":
      for (let i = 0; i < 3; i++)
        stroke(i, 9, (t) => [-length * t, (i - 1) * 9 + 17 * sin(4 * t + 2 * time + i) * t], 0.56);
      break;
    case "plum": {
      // A crooked twig breaks at the wrist. A blossom rides the cut and
      // the loose petals curl past the fingertips as the hand closes.
      const x = -23 - 10 * time, y = -14 - 4 * pulse;
      stroke(0, 4.8, (t) => [x * 1.65 * t, y * t + 5 * sin(6 * t)]);
      stroke(1, 2.8, (t) => [x * (0.57 + 0.48 * t), -6 + t * (y + 1) + 3 * sin(PI * t)]);
      stroke(2, 3.6, (t) => [-42 + 60 * t, 4 + (15 + 4 * pulse) * sin(PI * t)]);
      for (let k = 0; k < 5; k++) petal(ctx, x, y, k * TAU / 5 - time, 6 + 2 * pulse);
      bloom(ctx, x, y, 4, 1);
      for (let i = 0; i < 5; i++) {
        const a = (i - 2) * 0.88 + time * 1.1, r = 15 + 11 * time + (i % 2) * 5;
        petal(ctx, r * cos(a), r * sin(a), a + 2.4 * time, 4.5 - (i % 2));
      }
      break;
    }
    case "blossoms":
      stroke(0, 4, (t) => [-length * t, 11 * sin(5 * t - 3 * time)]);
      for (const j of [-1, 1]) {
        const x = -25 - time * 10 + 5 * j, y = j * (9 + 4 * pulse);
        for (let k = 0; k < 5; k++) petal(ctx, x, y, j * time * 2 + (k * TAU) / 5, 5 + 2 * pulse);
        bloom(ctx, x, y, 3, 1);
        petal(ctx, x - 6, y * 0.22, time * 3 + j, 4.5);
        petal(ctx, x + 10, y * 1.45, time * 2 - j, 4);
      }
      break;
    case "venom":
      for (let i = 0; i < 2; i++)
        stroke(i, 5, (t) => [-length * t, (i ? 10 : -10) + sin(6 * t + time * 3 + i) * 5]);
      for (let i = 0; i < 12; i++) {
        const u = (R() + time * 0.5) % 1, x = -10 - u * 32, y = (R() - 0.5) * 36;
        const r = (1.6 + R() * 3) * sin(PI * u);
        ctx.beginPath();
        ctx.arc(x, y, r, 0, TAU);
        ctx.fillStyle = "#b97503";
        ctx.fill();
        ctx.strokeStyle = "#ffec80";
        ctx.lineWidth = 0.9;
        ctx.stroke();
        bloom(ctx, x - r * 0.3, y - r * 0.3, r * 0.8, 1);
      }
      break;
    case "sixSuns":
      // Six hot cores flare out from the open palm on individual curls.
      for (let i = 0; i < 6; i++) {
        const a = i * TAU / 6 + 1.12 * time, r = 19 + 6 * pulse + 3 * time;
        const x = r * cos(a), y = r * sin(a);
        stroke(i, 5.2, (t) => {
          const d = r - 13 * (1 - t) ** 2, angle = a - 0.94 * (1 - t);
          return [d * cos(angle), d * sin(angle)];
        });
        bloom(ctx, x, y, 9 + pulse * 3, 0.95);
        dot(ctx, x, y, 3.6, "#a43206");
        dot(ctx, x, y, 2.8, "#ffbd21");
        dot(ctx, x - 0.5, y - 0.5, 2.2, "#fffde6");
        fleck(ctx, x * 1.22, y * 1.22, cos(a), sin(a), 7, 1.2, "#fffcca");
      }
      break;
    case "sun":
      for (let i = 0; i < 3; i++) arc(i, 23 + pulse * 2, (i * TAU) / 3 + time, 1.9, 3);
      for (let i = 0; i < 12; i++) {
        const a = i * PI / 6 + time, r = 24 + pulse * 2;
        fleck(ctx, r * cos(a), r * sin(a), cos(a), sin(a), 10, 1.6, "#fff6ad");
      }
      break;
    case "peaks":
      for (let i = 0; i < 3; i++)
        stroke(i, 4, (t) => [-length * t * 0.8, 7 * (i - 1) + 10 * abs(sin(6 * t - time))]);
      break;
    case "ivory":
      for (const j of [-1, 0, 1])
        stroke(j, j ? 3 : 5, (t) => [-(length - 9 * abs(j)) * t, j * (7 + 5 * t) + 2 * sin(5 * t + time)]);
      arc(0, 21 + pulse * 3, -1.1, 2.2, 2.4);
      break;
  }
  if (["fractures", "iron", "ivory", "peaks"].includes(style)) {
    for (let i = 0; i < 12; i++) {
      const a = (R() - 0.5) * 2.23, r = 20 + R() * 6 + time * 6;
      fleck(ctx, r * cos(a), r * sin(a), cos(a), sin(a), 2 + 5 * R(), 0.4 + R(), "#fff8be");
    }
  }
  return c;
}
// Fixed motifs share the subject's anchor and stay upright at every azimuth.
function decorate(c, style) {
  const ctx = c.getContext("2d");
  ctx.save();
  ctx.translate(c.width / 2, c.height / 2);
  ctx.scale(4, 4);
  if (style === "peaks") {
    for (let j of [-1, 1, 0]) {
      const x = 11 * j,
        y = j === 0 ? 7 : 13;
      brush(ctx, (t) => [x - 14 + 28 * t, y + abs(t - 0.5) * 18], 4.9, 443 + j, 1, true);
      fleck(ctx, x, y + 7, 0, -1, 18, 3.8, "#ffdf7d");
    }
  } else if (style === "vortex") {
    for (let j = 0; j < 3; j++)
      brush(
        ctx,
        (t) => {
          let a = (j * TAU) / 3 + 5 * t,
            r = 12 * (1 - t);
          return [r * cos(a), r * sin(a) + 1];
        },
        3.4,
        82 + j,
        0.97,
        true,
      );
    bloom(ctx, 0, 1, 9, 0.89);
  }
  ctx.restore();
}
function write(id, phase, index, c) {
  const [, style, ramp] = styles[id];
  tint(c, ramp, phase === "pose" && ["vortex", "mist", "venom"].includes(style));
  writeFileSync(join(process.argv[2], id + "-" + phase + "-" + index + ".png"), c.toBuffer("image/png"));
}
for (const id of Object.keys(styles)) {
  const [, style] = styles[id];
  for (let i = 0; i < 10; i++) write(id, "strike", i, wake(style, i));
}
for (const pose of new Set(Object.values(styles).map(([kind]) => kind))) {
  if (pose === "emblem") continue;
  const model = hand(pose),
    k = pose === "fist" ? 21 : pose === "grasp" ? 23 : 18;
  for (let i = 0; i < 32; i++) {
    const layer = paint(model, pose, (i * 360) / 32, k * 4);
    for (const [id, [kind, style]] of Object.entries(styles)) {
      if (kind !== pose) continue;
      const c = canvas(320, 320);
      c.getContext("2d").drawImage(
        layer,
        160 - layer.width / 2,
        160 - layer.height / 2 + (pose === "fist" || pose === "grasp" ? 0 : 25),
      );
      decorate(c, style);
      write(id, "pose", i, c);
    }
  }
}
// Tell the packer which layers to expect even if a rendered file is missing.
require("./paint_yue_sword.cjs").strikes(process.argv[2]);
console.log(JSON.stringify({
  ...Object.fromEntries(Object.entries(styles).map(([id, [kind]]) => [id, kind === "emblem" ? "emblem" : "pose"])),
  669: "pose",
}));
