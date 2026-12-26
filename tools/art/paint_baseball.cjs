// 野球拳 uses the hand mesh baker, with a spinning subject instead of a
// fixed view per azimuth. Model the thread so it foreshortens at the rim.
const { createCanvas } = require("@napi-rs/canvas");
const { sub, unit, cross, plus, mesh, rasterize } = require("./paint_mesh.cjs");
const { dot, glow, random } = require("./paint_brushes.cjs");
const { arc, stroke } = require("./impact_brushes.cjs");
const { PI, sin, cos, sqrt, max } = Math;
const turn = 2 * PI;

function baseball() {
  const pts = [], faces = [];
  function surface(kind, rows, columns, ring) {
    for (let i = 0; i <= rows; ++i) {
      const point = ring(i / rows), start = pts.length;
      for (let j = 0; j < columns; ++j) {
        const a = start + j, b = start + (j + 1) % columns;
        pts.push({ p: point(turn * j / columns), n: [0, 0, 0], kind });
        // Each polar cell of the sphere has only one triangle.
        if (i && (kind || i > 1)) faces.push([a - columns, b - columns, a]);
        if (i && (kind || i < rows)) faces.push([a, b - columns, b]);
      }
    }
  }
  surface(0, 64, 128, u => {
    const lat = PI * (u - .5);
    return a => [cos(lat) * cos(a), cos(lat) * sin(a), sin(lat)];
  });

  // One closed seam separates two interlocking figure-eight panels.
  function seam(t) {
    const x = .73 * cos(t) + .27 * cos(3 * t), y = .73 * sin(t) - .27 * sin(3 * t);
    return [(x + y) / Math.SQRT2, (y - x) / Math.SQRT2, 2 * Math.sqrt(.73 * .27) * sin(2 * t)];
  }
  function cord(kind, count, center, radius) {
    surface(kind, count, 10, u => {
      const p = center(u), axis = unit(sub(center(u + .0001), center(u - .0001)));
      const b = unit(cross(axis, p)), n = cross(b, axis);
      return a => plus(plus(p, n, radius * cos(a)), b, radius * sin(a));
    });
  }
  cord(1, 320, u => seam(turn * u), .017);
  // Exaggerate the spacing and thickness for a ball about 32 pixels across.
  // Sink the ends of each chevron under the surface.
  for (let i = 0; i < 60; ++i) {
    const t = turn * i / 60, p = seam(t);
    const along = unit(sub(seam(t + .001), seam(t - .001))), across = cross(p, along);
    for (const s of [-1, 1]) {
      cord(2, 10, u => {
        const q = unit(plus(plus(p, along, .098 * u - .05), across, s * .14 * u));
        return q.map(x => x * (.986 + .025 * sin(PI * u) - .035 * u ** 3));
      }, .031);
    }
  }
  return mesh(pts, faces);
}

const ball = baseball();
function render(angle, tilt, release = 0) {
  const size = 320;
  const project = ([x, y, z]) => {
    const u = cos(tilt) * x + sin(tilt) * z;
    return [cos(angle) * u - sin(angle) * y, sin(angle) * u + cos(angle) * y, cos(tilt) * z - sin(tilt) * x];
  };
  const shade = ([x, y, z]) => .47 * x - .61 * y + .63 * z;
  const radius = size * .248;
  const { depth, ids, light, dist } = rasterize(ball, project, shade, radius, size);
  const frame = createCanvas(size, size), c = frame.getContext("2d");
  c.save();
  c.translate(size / 2, size / 2);
  c.scale(radius / 20, radius / 20);
  glow(c, 0, 0, 34, 34, "#ffdfa8");

  // A rotating shell of pinpricks and sparks. Generate the same points in
  // model space on every frame so the gaps travel with the spin.
  const rng = random(685);
  for (let i = 0; i < 1150; ++i) {
    const a = turn * rng(), h = 2 * rng() - 1, r = sqrt(1 - h * h);
    const [x, y, z] = project([r * cos(a), r * sin(a), h]);
    const drift = rng() ** 5, d = 20 + drift * (5 + 3 * sin(a * 5 + angle)) + release * rng() * 10;
    const w = (.19 + .86 * rng() ** 4) * (1 - .46 * drift);
    const hot = sin(a * 9 + angle * 2 + 7 * h) + z;
    dot(c, d * x, d * y, w, hot > .2 ? "#ffffff" : hot > -.7 ? "#fff1c8cf" : "#faf7ef77");
  }
  c.restore();

  // Pearl highlights over a translucent body. The flecks show through
  // the shadow, then separate as the pressure front passes the ball.
  const layer = createCanvas(size, size), ink = layer.getContext("2d");
  const image = ink.createImageData(size, size);
  for (let i = 0; i < depth.length; ++i) {
    if (depth[i] < -10) continue;
    const n = light[i], rim = (1 - max(0, depth[i])) ** 2;
    const pulse = sin(53 * dist[i] + 13 * depth[i] + angle * 3);
    if (ids[i]) {
      const hot = max(0, n + pulse * .22);
      image.data.set([142 + 68 * n, 21 + 73 * hot ** 2, 18 + 55 * hot, 239 + 26 * pulse], 4 * i);
    } else {
      const pearl = 224 + 68 * n + 76 * rim - 53 * (1 - max(0, n)) ** 2;
      image.data.set([pearl + 6, pearl, pearl - 10 + 27 * rim, 185 + 39 * n + 32 * pulse], 4 * i);
    }
  }
  ink.putImageData(image, 0, 0);
  c.globalAlpha = 1 - release;
  c.drawImage(layer, 0, 0);
  c.translate(size / 2, size / 2);
  c.scale(radius / 20, radius / 20);
  const silk = ["#a68b73", "#eedbb8", "#fffbe6", "#ffffff"];
  arc(c, silk, 0, 0, 20, 20, angle + .4, 3.5, .7);
  arc(c, silk, 0, 0, 21, 21, angle + 3.8, 2.1, .43);
  stroke(c, silk, u => [-35 + u * 45, 5 + 6 * sin(4 * u + angle) - 2 * u], .54);
  stroke(c, silk, u => [-31 + u * 38, -8 + 3 * sin(3 * u + angle * 2)], .31);
  return frame;
}

module.exports = { render };
