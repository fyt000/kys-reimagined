const { PI, sin } = Math;
const tau = 2 * PI;

function random(seed) {
  return () => (seed = (Math.imul(seed, 1664525) + 1013904223) >>> 0) / 4294967296;
}

function dot(c, x, y, r, color) {
  c.fillStyle = color;
  c.beginPath();
  c.arc(x, y, r, 0, tau);
  c.fill();
}

function glow(c, x, y, w, h, color) {
  c.save();
  c.translate(x, y);
  c.scale(w, h);
  const g = c.createRadialGradient(0, 0, 0, 0, 0, 1);
  g.addColorStop(0, color + "dd");
  g.addColorStop(0.32, color + "66");
  g.addColorStop(1, color + "00");
  dot(c, 0, 0, 1, g);
  c.restore();
}

// Two offset edges give each stroke variable pressure and independently tapered ends.
function brush(c, x, length, color, center, width, steps = 30) {
  c.beginPath();
  for (const sign of [1, -1]) {
    for (let i = 0; i <= steps; i++) {
      const u = sign === 1 ? i / steps : 1 - i / steps;
      c.lineTo(x + u * length, center(u) + sign * width(u));
    }
  }
  c.closePath();
  c.fillStyle = color;
  c.fill();
}

function leaf(c, x, y, angle, length, w, colors) {
  c.save();
  c.translate(x, y);
  c.rotate(angle);
  const curve = t => -w * sin(t * PI);
  for (const [i, color] of colors.entries()) {
    brush(c, 0, length, color, t => curve(t) - i * w * .21,
      t => w * sin(t * PI) * [1, .59, .16][i], 12);
  }
  c.restore();
}

function shard(c, x, y, length, h, dy, colors) {
  c.save();
  c.translate(x, y);
  const pts = [[0, 0], [length * .42, dy * .42 - h], [length, dy], [length * .33, dy * .33 + h]];
  for (let i = 0; i < pts.length; i++) {
    c.beginPath();
    c.moveTo(length * .52, dy * .52);
    c.lineTo(...pts[i]);
    c.lineTo(...pts[(i + 1) % 4]);
    c.fillStyle = colors[i];
    c.fill();
  }
  c.restore();
}

// pack-vfx reads four keys per phase or a full 16-frame flight loop.
function baseSheet(paintKey, flightOnly = false) {
  const sheet = require("@napi-rs/canvas").createCanvas(2048, 2048);
  const c = sheet.getContext("2d");
  for (let row = 0; row < 4; ++row) {
    const phase = flightOnly ? 1 : row;
    const [w, h] = [[112, 112], [208, 104], [152, 152], [112, 112]][phase];
    for (let key = 0; key < 4; ++key) {
      c.save();
      c.translate(512 * key + 256, 512 * row + 256);
      c.scale(512 / w, 512 / h);
      paintKey(c, phase, flightOnly ? 4 * row + key : key);
      c.restore();
    }
  }
  return sheet.toBuffer("image/png");
}

module.exports = { random, dot, glow, brush, leaf, shard, baseSheet };
