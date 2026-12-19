// Shared pigments and tapered strokes for both kinds of impact.
const { dot } = require("./paint_brushes.cjs");
const { PI, sin, cos, abs, max, min } = Math;
const clamp = p => min(1, max(0, p));
const open = p => 1 - (1 - clamp(p)) ** 3;

// Ink, body, reflected light and cutting edge.
const jade = ["#043b39", "#008665", "#50ffb2", "#eaffdb"];
const gold = ["#5f2819", "#d56b21", "#ffbf42", "#fff9bc"];
const pearl = ["#382f48", "#8b7771", "#ffc774", "#fffce2"];
const steel = ["#172337", "#446187", "#9ce1ff", "#f7ffff"];
const night = ["#130e39", "#3322b9", "#917fff", "#fff0e8"];
const scarlet = ["#3b0e28", "#ba1531", "#ff5a48", "#fff1ce"];
const ruby = ["#370528", "#aa1149", "#ff4299", "#ffded6"];
const ice = ["#062455", "#166ab8", "#58dbff", "#e9ffff"];
const pine = ["#142b28", "#186650", "#83d96e", "#ffffbd"];
const flame = ["#5a1815", "#e14311", "#ff9a13", "#fff897"];
const ink = ["#100e1b", "#38182b", "#b72d31", "#ffab65"];
const silk = ["#431537", "#bb3868", "#ff90b7", "#fff2e6"];
const mist = ["#392451", "#8850c6", "#ce9bfa", "#fff3ff"];
const surf = ["#0b2742", "#067c9e", "#4ce7ee", "#e1ffff"];

function at(c, x, y, angle, paint) {
  c.save();
  c.translate(x, y);
  c.rotate(angle);
  paint();
  c.restore();
}

function gradient(c, x, y, x2, y2, colors) {
  const g = c.createLinearGradient(x, y, x2, y2);
  colors.forEach((color, i) => g.addColorStop(i / (colors.length - 1), color));
  return g;
}

// Sample a pressure stroke once. Following the normals keeps the reflected
// edge on one side even where the brush turns sharply back on itself.
function stroke(c, palette, spine, width, bias = 0) {
  const [ink, body, light, edge] = palette;
  const points = [];
  const n = 38;
  for (let i = 0; i <= n; i++) {
    const u = i / n, [x, y] = spine(u);
    const [xa, ya] = spine(u - .001), [xb, yb] = spine(u + .001);
    const w = width * sin(PI * u) ** .76 * (1 + bias * (2 * u - 1));
    const k = w / Math.hypot(xb - xa, yb - ya);
    points.push([x, y, (ya - yb) * k, (xb - xa) * k]);
  }
  // A curl can extend far beyond its endpoints. Span the entire brush so
  // that the reflected color never clamps to a single flat patch.
  const [x, y] = points[0], [x2, y2] = points[n];
  const dx = x2 - x, dy = y2 - y;
  const offsets = points.map(([a, b]) => ((a - x) * dx + (b - y) * dy) / (dx * dx + dy * dy));
  const start = min(...offsets), end = max(...offsets);
  function band(a, b, colors, grain = 0) {
    c.beginPath();
    for (let i = 0; i <= n; i++) {
      const [x, y, dx, dy] = points[i];
      const back = a + grain * (.47 * sin(i * .73) + .32 * sin(i * 1.8) + .21 * sin(i * .44));
      c.lineTo(x + back * dx, y + back * dy);
    }
    for (let i = n; i >= 0; i--) {
      const [x, y, dx, dy] = points[i];
      c.lineTo(x + b * dx, y + b * dy);
    }
    c.closePath();
    c.fillStyle = gradient(c, x + start * dx, y + start * dy, x + end * dx, y + end * dy, colors);
    c.fill();
  }
  band(-1.94, 1.28, [body + "00", ink + "33", body + "61", body + "00"], .42);
  band(-1.44, 1.16, [ink + "08", ink + "97", ink + "b8", body + "22"], .31);
  band(-1.16, .94, [ink + "40", body + "d1", light + "d3", body + "57"], .2);
  band(-.56, 1, [body + "28", light + "dd", edge, light + "7a"], .17);
  band(.18, .96, [light + "00", edge, edge, edge + "50"]);
  band(-1.42, -1.27, [body + "00", light + "83", body + "00"]);
}

function cut(c, palette, angle, length, width, bend, x = 0, y = 0) {
  at(c, x, y, angle, () => {
    stroke(c, palette, u => [(u - .5) * length, bend * (4 * u * (1 - u) - 1)], width, -.32);
  });
}

function arc(c, palette, x, y, rx, ry, angle, span, width) {
  stroke(c, palette, u => {
    const a = angle + span * (u - .5);
    return [x + rx * cos(a), y + ry * sin(a)];
  }, width, .35);
}

// Individual petals roll edge-on as they drift. The notch and short stamen
// keep the bloom legible even when the sprite is only a few dozen pixels high.
function petal(c, x, y, angle, size, roll) {
  at(c, x, y, angle, () => {
    c.scale(size, size * roll);
    c.beginPath();
    c.moveTo(0, 0);
    c.bezierCurveTo(4, -8, 14, -10, 20, -5);
    c.quadraticCurveTo(22, -2, 17, 0);
    c.bezierCurveTo(24, 3, 16, 10, 8, 6);
    c.quadraticCurveTo(3, 4, 0, 0);
    c.fillStyle = gradient(c, 1, -2, 16, 4, [ruby[0], ruby[2], silk[2], silk[3]]);
    c.fill();
    c.strokeStyle = "#6a15379c";
    c.lineWidth = 1;
    c.stroke();
    cut(c, gold, -.16, 11, .8, -.37, 6, -.7);
    dot(c, 11, -1.4, 1.2, "#fff4b1");
  });
}

module.exports = {
  clamp, open, at, gradient, stroke, cut, arc, petal,
  jade, gold, pearl, steel, night, scarlet, ruby, ice, pine, flame, ink, silk, mist, surf,
};
