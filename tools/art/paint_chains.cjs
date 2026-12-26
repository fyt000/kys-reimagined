const { Path2D } = require("@napi-rs/canvas");
const { random, dot, glow, brush, leaf, shard } = require("./paint_brushes.cjs");
const { sin, cos, PI, abs } = Math;
const tau = 2 * PI;

function ribbon(c, id, time) {
  const jade = id === 378, ice = id === 481;
  const color = jade ? "#12fdae" : ice ? "#16bcff" : "#ffb636";
  const rng = random(id);
  const spine = u => sin(PI * u) * (jade ? 10 * sin(9 * u - time) :
    ice ? 3 * sin(12 * u - time) : 8 * sin(3 * PI * u - time));
  for (const s of [-1, 1]) {
    const bend = u => s * spine(u);
    brush(c, 0, 256, color + "38", bend, u => 7 * sin(PI * u), 72);
    for (let j = 0; j < 6; j++) {
      const v = rng() * .52, len = .38 + rng() * .32;
      const d = 4 + 10 * rng();
      brush(c, v * 256, len * 256, j % 2 ? color + "bb" : "#fffdd9bf",
        t => bend(v + len * t) + s * d * sin(PI * t) * (.7 + .3 * sin(time + j)),
        t => (.28 + j * .048) * sin(PI * t));
    }
    const dark = jade ? "#047864" : ice ? "#1256c1" : s === 1 ? "#130f26" : "#fff1c8";
    const light = jade ? "#4affad" : ice ? "#59efff" : s === 1 ? "#32273b" : "#fffbec";
    for (const [w, ink, offset] of [[4.3, dark, 0], [3, light, -.3], [1.25, "#fffef1", -1.8]]) {
      brush(c, 0, 256, ink, t => bend(t) + s * offset,
        t => (.28 + .72 * sin(PI * t)) * w * (.86 + .14 * sin(18 * t - time)), 80);
    }
  }
  for (let j = 0; j < 40; j++) {
    const u = (rng() + time / tau) % 1;
    const side = j % 2 ? 1 : -1;
    const x = 256 * u, y = (4 + rng() * 16) * side * sin(PI * u);
    dot(c, x, y, (.4 + rng()) * sin(PI * u), j % 3 ? color : "#ffffff");
  }
  for (let j = 0; j < (ice ? 14 : 7); j++) {
    const u = (j + .5) / (ice ? 14 : 7);
    const s = j % 2 ? 1 : -1;
    const y = s * (9 + 4 * sin(j * 2 - time));
    c.save();
    c.globalAlpha = .48 + .52 * sin(PI * u);
    // Alternating accents drift in place so the loop doesn't swap sides.
    const hub = u * 256 + 5 * sin(j - time);
    if (jade) {
      leaf(c, hub - 12, y, s * .36, 25, 4.1, ["#003937", "#50eb91", "#feffad"]);
      leaf(c, hub - 5, y, s * .85, 12, 2.3, ["#005242", "#8dff90", "#fffaba"]);
    } else if (ice) {
      shard(c, hub - 17, y, 26 + rng() * 12, 5.2, -s * 14,
        ["#2467bd", "#eaffff", "#6ef6ff", "#2889f5"]);
    } else {
      glow(c, hub, y, 12, 10, color);
      dot(c, hub, y, 4, "#ffe18b");
      dot(c, hub, y, 3.2, s > 0 ? "#110d24" : "#fffef4");
      dot(c, hub - 1.2, y - 1.2, .9, "white");
    }
    c.restore();
  }
  glow(c, 246, 0, 15, 11, color);
}

function stone(c, x, y, radius, black) {
  c.save();
  c.translate(x, y);
  c.scale(radius / 10, radius / 10);
  const g = c.createRadialGradient(-4, -5, 1, 0, 0, 10);
  g.addColorStop(0, black ? "#69637a" : "#ffffff");
  g.addColorStop(.6, black ? "#141025" : "#fff3da");
  g.addColorStop(1, black ? "#06050a" : "#c48037");
  dot(c, 0, 0, 11, "#ffe295");
  dot(c, 0, 0, 10, g);
  dot(c, -4, -5, 1.7, "#ffffff");
  c.restore();
}

// The spark is a separate, uncompressed sprite, even on the shortest hop.
function ribbonTip(c, id, time) {
  if (id === 378) {
    glow(c, 3, 0, 29, 14, "#00ff9d");
    shard(c, -17, 0, 47, 6, 0, ["#36dbba", "#fffde0", "#a8ffde", "#008568"]);
    for (const s of [-1, 1]) {
      leaf(c, -10, 0, s * 2.42, 21, 3, ["#04604b", "#56ffac", "#ffffbd"]);
      leaf(c, -13, 0, s * 1.17, 13, 2, ["#9e4410", "#ffce46", "#fffed4"]);
    }
    dot(c, -11, 0, 4, "#fcca44");
    dot(c, -11, 0, 2.5, "#ffffd9");
    glow(c, 13 + 8 * sin(time), -1, 9, 6, "#ffffff");
  } else {
    for (const s of [1, -1]) {
      const x = s * 10, y = s * sin(time) * 3;
      glow(c, x, y, 20, 19, "#ffae32");
      stone(c, x, y, 10, s > 0);
    }
  }
}

// Contact plays once. The outgoing link is free to travel while the material settles.
function ribbonBurst(c, id, p) {
  const rng = random(id);
  const spread = 1 - (1 - p) ** 3;
  const jade = id === 378, ice = id === 481;
  const color = jade ? "#48ffb4" : ice ? "#69d9ff" : "#ffc456";
  c.globalAlpha = (1 - p) ** 3;
  glow(c, 0, 0, 54, 42, color);
  glow(c, 0, 0, 30, 16, "#ffffed");
  c.globalAlpha = 1 - p ** 2;
  if (jade) {
    // A curved cut throws leaves into a short, curling eddy.
    c.save();
    c.rotate(-.59 + p * .38);
    c.globalAlpha = (1 - p) ** 3;
    for (const [width, ink] of [[7, "#00bc89"], [4, "#8affc6"], [1.8, "#fffecf"]])
      brush(c, -53, 106, ink, u => 12 * sin(PI * u) - 10, u => width * sin(PI * u));
    c.restore();
    for (let i = 0; i < 7; i++) {
      const a = i * tau / 7 + 1.4 * spread + .22 * sin(i);
      const r = 6 + spread * (32 + 16 * rng());
      const roll = .38 + .62 * abs(cos(i + 6 * p));
      leaf(c, r * cos(a), r * sin(a) * .68 + 19 * p * p, a + p * 3,
        13 + 9 * rng(), 4.8 * roll, ["#005342", "#49ed9b", "#eeff9a"]);
    }
  } else if (ice) {
    // Freeze for a beat, then split along the facets and fall.
    const split = Math.max(0, (p - .2) / .8);
    for (let i = 0; i < 11; i++) {
      const a = i * tau / 11 + .24 * rng();
      const r = 3 + (26 + 16 * rng()) * (1 - (1 - split) ** 2);
      const length = (17 + 17 * rng()) * Math.min(1, .48 + 4 * p) * (1 - .73 * split);
      c.save();
      c.translate(r * cos(a), r * sin(a) * .74 + 27 * split ** 2);
      c.rotate(a + split * (i % 2 ? 1.4 : -1.4));
      shard(c, 0, 0, length, length * .21, -2, ["#3997fe", "#efffff", "#7bf4ff", "#17559f"]);
      c.restore();
    }
  } else {
    // Stones land in succession on three intersections of a fading board.
    c.save();
    c.scale(1, .68);
    c.rotate(PI / 4);
    c.globalAlpha = .85 * (1 - p);
    for (let i = 0; i < 2; i++) {
      for (const row of [-20, 0, 20])
        brush(c, -45, 90, "#ffe199", () => row, t => 1.05 * sin(PI * t));
      c.rotate(PI / 2);
    }
    c.restore();
    for (const [i, x, y] of [[0, 0, 0], [1, -28, 0], [2, 14, -13]]) {
      const age = p - .11 * i;
      if (age < 0) continue;
      const height = 15 * Math.max(0, 1 - age * 9) ** 2;
      glow(c, x, y, 21, 12, "#ffab23");
      stone(c, x, y - height, 9 - i, i !== 1);
    }
  }
}

// Tips and contacts stay at their logical size even when the link is foreshortened.
function at(c, x, y, angle, draw) {
  c.save();
  c.translate(x, y);
  c.rotate(angle);
  draw();
  c.restore();
}

function shape(c, path, fill, stroke) {
  const outline = new Path2D(path);
  c.fillStyle = fill;
  c.fill(outline);
  if (stroke) {
    c.strokeStyle = stroke;
    c.lineWidth = 1.2;
    c.stroke(outline);
  }
}

function glint(c, x, y, size, color) {
  glow(c, x, y, size * 1.85, size * 1.5, color);
  at(c, x, y, 0, () => {
    for (let i = 0; i < 2; ++i) {
      brush(c, -size, 2 * size, "#fffde9", () => 0, u => size * .18 * sin(PI * u) ** 7);
      c.rotate(PI / 2);
    }
  });
}

// A crescent has a colored back, thin lit cutting edge and no opaque center.
function crescent(c, x, y, angle, r, span, width, [rim, edge]) {
  at(c, x, y, angle, () => {
    for (const bright of [false, true]) {
      c.beginPath();
      for (const side of [1, -1]) {
        for (let i = 0; i <= 32; ++i) {
          const u = side > 0 ? i / 32 : 1 - i / 32;
          const a = (u - .5) * span;
          const d = r + width * sin(PI * u) * (bright ? .68 + side * .32 : side);
          c.lineTo(d * cos(a), d * sin(a));
        }
      }
      c.fillStyle = bright ? edge : rim;
      c.fill();
    }
  });
}

function strand(c, bend, w, [ink, body, light]) {
  for (const [size, color, offset] of [[2.3, body + "34", 0], [1, ink, 0], [.68, body, -.1], [.23, light, -.42]])
    brush(c, 0, 256, color, u => bend(u) + offset * w * sin(PI * u),
      u => size * w * (.13 + .87 * sin(PI * u)), 96);
}

function flash(c, p, color) {
  c.globalAlpha = (1 - p) ** 3;
  glow(c, 0, 0, 47, 39, color);
  glow(c, 0, 0, 26, 16, "#fffce4");
  c.globalAlpha = 1 - p * p;
  return 1 - (1 - p) ** 2;
}

const amber = ["#a5490c", "#ffb329", "#fff6b2"];
const azure = ["#182675", "#569fff", "#defcff"];
const violet = ["#471076", "#b05aff", "#fff0ff"];
const pearl = ["#475976", "#b8eaff", "#ffffff"];
const scarlet = ["#75092c", "#ff3656", "#ffedaf"];

// 彈指神通. The pebble punches through successive compressed air fronts.
function flick(c, id, t) {
  strand(c, () => 0, 2.4, amber);
  for (let i = 0; i < 5; ++i) {
    const u = (i + t / tau) / 5, x = u * 256, h = sin(PI * u);
    c.globalAlpha = h;
    for (const s of [-1, 1]) {
      brush(c, x - 40, 40, "#ffcf63", k => s * h * 14 * (1 - k * k), k => sin(PI * k) * 1.25);
    }
    at(c, x, 0, 0, () => {
      c.scale(.41, 1);
      crescent(c, -15, 0, 0, 16, PI, 2.8, ["#e7851a", "#fffed5"]);
    });
    glint(c, x, 0, 7, "#ff9b1c");
  }
}

function pebble(c, id, t) {
  glow(c, -2, 0, 29, 19, "#ff9b20");
  for (const s of [-1, 1])
    brush(c, -30, 36, "#ffeb99", u => s * u * (8 + sin(t)), u => 2.4 * sin(PI * u));
  at(c, 5, 0, t, () => {
    shape(c, "M-10 -3 L-4 -9 L5 -8 L10 0 L6 7 L-3 9 L-9 5 Z", "#693920", "#fff9ac");
    shape(c, "M-9 -3 L-4 -8 L5 -7 L1 -1 L-5 3 Z", "#f5b855");
    shape(c, "M5 -7 L9 0 L6 6 L1 -1 Z", "#b66c2c");
  });
  glint(c, 1, -5, 5, "#fff2a0");
}

function ricochet(c, id, p) {
  const u = flash(c, p, "#ffbd37"), rng = random(id);
  for (let i = 0; i < 12; i++) {
    const a = i * 2.4, r = 6 + (19 + rng() * 28) * u;
    at(c, r * cos(a), r * sin(a) + 14 * p * p, a + i * p, () =>
      shard(c, -6, 0, 10 + 7 * rng(), 2.6, 1, ["#97441a", "#ffb945", "#fffad5", "#e98929"]));
  }
  glint(c, 0, 0, 33 * (1 - p), "#ffbb21");
  for (let i = 0; i < 3; i++)
    crescent(c, 0, 0, i * tau / 3 + u, 8 + 40 * u, 1.3, 3 * (1 - p), amber.slice(1));
}

// 幻陰指. A spectral pointing hand, with delayed ghost prints and a cold puncture.
function phantom(c, id, t) {
  for (let j = 0; j < 4; ++j) {
    const s = j % 2 ? -1 : 1;
    const y = u => s * sin(PI * u) * (6 + 7 * sin(u * 12 + j * .8 - t));
    strand(c, y, j < 2 ? 3.4 : 1.3, j < 2 ? azure : pearl);
  }
  for (let j = 0; j < 3; ++j) {
    const u = (j + t / tau) / 3;
    c.globalAlpha = .55 * sin(PI * u);
    at(c, 256 * u, 0, 0, () => { c.scale(.77, .77); finger(c, id, t); });
  }
}

function finger(c, id, t) {
  glow(c, 1, 0, 29, 19, "#386fff");
  shape(c, "M-28 -10 Q-18 -9 -12 -11 L-4 -13 L7 -11 L13 -6 L25 -5 Q31 -3 26 1 L9 2 Q14 6 9 9 L6 10 Q5 14 0 14 L-9 13 L-17 9 L-28 9 Z",
    "#234399", "#b5f7ff");
  shape(c, "M-22 -8 L-4 -12 L6 -10 L11 -6 L-2 -5 L-9 0 L-22 3 Z M-6 2 L2 -4 L25 -4 Q29 -3 25 0 L7 0 L3 3 Z",
    "#83cbff");
  shape(c, "M-6 4 L8 2 L10 5 L6 7 L-5 7 Z M-6 9 L5 8 L3 12 L-5 12 Z", "#579afa");
  shape(c, "M-10 -8 L-4 -11 L6 -9 L-3 -9 Z M2 -3 L24 -4 L24 -2 L1 -2 Z", "#ffffff");
  glint(c, 24, -2, 5 + sin(t), "#8affff");
}

function puncture(c, id, p) {
  const u = flash(c, p, "#52aaff");
  for (let i = 0; i < 6; i++) {
    const a = i * PI / 3 + u * .8;
    at(c, 0, 0, a, () => {
      leaf(c, 7 + u * 33, 0, PI - .4, 14 + 18 * u, 3, azure);
      glint(c, 11 + 36 * u, 0, 5 * (1 - p), "#64f8ff");
    });
  }
  dot(c, 0, 0, 11 * (1 - p), "#060d45");
  glint(c, 0, 0, 24 * (1 - p), "#55aaff");
}

// 雷震劍法. Stacked vibration echoes follow a violet steel blade.
function tremor(c, id, t) {
  strand(c, u => sin(PI * u) * sin(21 * u - t) * 3, 4.1, violet);
  for (let i = 0; i < 6; ++i) {
    const u = (i + t / tau) / 6;
    c.globalAlpha = sin(PI * u);
    for (const s of [-1, 1]) {
      const x = 256 * u, y = 16 * s;
      shard(c, x - 19, y, 41, 4, -y, ["#6724d8", "#a16cff", "#fffaff", "#4928a6"]);
      shard(c, x - 34, y, 41, 1.4, -y, ["#6724d8", "#b794ff", "#ffffff", "#7141be"]);
    }
  }
}

function sword(c, colors) {
  const [dark, metal, edge] = colors;
  shape(c, "M-15 -5 L18 -4 L30 0 L18 4 L-15 5 Z", metal, dark);
  shape(c, "M-15 -4 L18 -3 L30 0 L-15 0 Z", edge);
  shape(c, "M-15 1 L20 1 L-15 4 Z", dark);
  shape(c, "M-29 -2 H-15 V2 H-29 Z M-10 -11 L-13 -3 L-13 3 L-10 11 L-17 7 L-19 0 L-17 -7 Z",
    "#c17c26", "#ffe594");
  dot(c, -15, 0, 3, metal);
}

function thunderTip(c, id, t) {
  glow(c, 1, 0, 30, 18, "#ad54ff");
  for (const s of [-1, 1])
    brush(c, -25, 46, "#cda4ff", u => s * (7 + 3 * sin(t + u * 4)), u => 1.6 * sin(PI * u));
  sword(c, violet);
  glint(c, 6 + 10 * cos(t), -3, 6, "#b685ff");
}

function thunderCut(c, id, p) {
  const u = flash(c, p, "#9a4cff");
  at(c, 0, 0, -.87, () => {
    for (let i = -1; i <= 1; i++) {
      const h = i * (6 + u * 17);
      const length = (1 - .13 * abs(i)) * 62;
      brush(c, -length, length * 2, "#923bf7", k => h + 4 * sin(PI * k), k => 5 * sin(PI * k) * (1 - p));
      brush(c, -length, length * 2, "#fff7ff", k => h + 3 * sin(PI * k), k => 2 * sin(PI * k) * (1 - p));
    }
  });
}

// 兩儀劍法. Opposed sword currents cross, separate and meet again at the seal.
function twin(c, id, t) {
  for (const s of [-1, 1]) {
    const y = u => s * sin(PI * u) * 10 * sin(tau * u - t);
    const colors = s < 0 ? ["#0d485f", "#0cbcbf", "#b9fff7"] : pearl;
    strand(c, y, 5.8, colors);
    for (let j = 0; j < 2; j++) {
      const u = (t / tau + j + s * .18 + 1) % 2 / 2;
      c.save();
      c.globalAlpha = sin(PI * u);
      at(c, u * 256, y(u), Math.atan((y(u + .01) - y(u - .01)) / 5.12),
        () => { c.scale(.76, .76); sword(c, colors); });
      c.restore();
    }
  }
}

function polarity(c, id, t) {
  glow(c, 0, 0, 28, 23, "#3ffff5");
  dot(c, 0, 0, 15, "#95fff6");
  dot(c, 0, 0, 13.5, "#083e58");
  shape(c, "M0 -13 A13 13 0 0 1 0 13 A6.5 6.5 0 0 1 0 0 A6.5 6.5 0 0 0 0 -13", "#f3fff5");
  dot(c, 0, -6.5, 2.5, "#ffffff");
  dot(c, 0, 6.5, 2.5, "#064758");
  for (const a of [0, PI])
    crescent(c, 0, 0, a + t, 18, 2.3, 1.7, ["#18c3c6", "#d7fff6"]);
}

function crossing(c, id, p) {
  const u = flash(c, p, "#43dfef");
  for (const s of [-1, 1]) {
    const colors = s > 0 ? ["#22c9ce", "#b7ffff"] : ["#71acd3", "#ffffff"];
    at(c, 0, 0, s * (.38 + u * .7), () => {
      for (let i = 0; i < 2; i++)
        brush(c, -56, 112, colors[i], k => s * (sin(PI * k) - 1) * 13, k => (5 - i * 3) * sin(PI * k) * (1 - p));
    });
    crescent(c, 0, 0, (s > 0 ? 0 : PI) - 2.2 * u, 12 + 40 * u, 2.8, 4 * (1 - p), colors);
  }
}

// 神門十三劍. Six mirrored pairs of silver blades converge on a single point.
const shenmenSteel = ["#394977", "#99bbde", "#f4ffff"];
function shenmenCast(c, p) {
  const open = sin(PI * Math.min(1, (p + .09) * 1.12));
  c.translate(-23 + p * 23, 0);
  for (let i = 6; i >= 0; --i) {
    for (const side of i ? [-1, 1] : [1]) {
      at(c, 0, 0, side * i * .19 * open, () => {
        c.globalAlpha = (1 - p ** 3) * (i ? open : 1);
        c.scale(.94 - i * .044, .52);
        c.translate(21, 0);
        sword(c, shenmenSteel);
        glint(c, 28, 0, 4 + 3 * cos(i - p * tau), "#ffe29a");
      });
    }
  }
  glint(c, 3, 0, 14 * (1 - p), "#ffd780");
}

function shenmenTrail(c, id, t) {
  strand(c, () => 0, 2.1, ["#58456a", "#efae43", "#fffde7"]);
  for (let i = 0; i < 6; ++i) {
    const beat = t - i * tau / 6;
    const x = 4 + 33 * i + 4 * sin(beat);
    const y = (9 + 7 * sin(PI * i / 5)) * (1 + .15 * cos(beat));
    const pulse = (.5 + .5 * cos(beat)) ** 3;
    for (const side of [-1, 1]) {
      at(c, x, side * y, -side * (.11 + .025 * i), () => {
        brush(c, -12, 64, "#ffc9589c", () => 0, u => 1.2 * sin(PI * u));
        c.translate(24, 0);
        c.scale(.83, .44);
        sword(c, shenmenSteel);
      });
      glint(c, x + 13, side * (y - 2), 2 + pulse * 4, "#ffe090");
    }
  }
}

function shenmenTip(c, id, t) {
  glow(c, 0, 0, 31, 12, "#ffca59");
  for (const side of [-1, 1])
    brush(c, -30, 54, "#ffdd87", u => side * (14 + 2 * sin(t)) * (1 - u), u => 1.4 * sin(PI * u));
  sword(c, ["#283765", "#a3c2e2", "#ffffff"]);
  glint(c, 9 - 11 * cos(t), -2, 7, "#fff1ab");
}

function shenmenBurst(c, id, p) {
  const spread = flash(c, p, "#ffd26a");
  // A pinprick opens into a crown of thirteen tapered steel splinters.
  for (let i = 0; i < 13; ++i) {
    const a = i * tau / 13 - PI / 2;
    const r = (i % 2 ? 33 : 46) * spread;
    const length = (i % 2 ? 14 : 23) * (1 - p * p);
    at(c, r * cos(a), r * sin(a), a, () => {
      brush(c, -r, r + length, "#ffcb5d", () => 0, u => 1.1 * sin(PI * u) * (1 - p));
      shard(c, 0, 0, length, 2.6 * (1 - p), 0, ["#7794c6", "#ffffff", "#ffe296", "#536895"]);
    });
  }
  glint(c, 0, 0, 21 * (1 - p), "#ffca4d");
}

// 七星劍法. Seven stars trace a bent handle and four-corner bowl.
const dipper = [[-45, -12], [-28, -10], [-13, 0], [4, 1], [12, 19], [36, 14], [39, -7]];
function constellation(c, points, phase, scale) {
  c.beginPath();
  for (const [x, y] of [...points, points[3]]) c.lineTo(x, y);
  c.lineWidth = 2.4 * scale;
  c.strokeStyle = "#9d6029";
  c.stroke();
  c.lineWidth = 1.05 * scale;
  c.strokeStyle = "#fff1a6";
  c.stroke();
  for (const [i, [x, y]] of points.entries()) {
    const pulse = (.5 + .5 * cos(phase - tau * i / 7)) ** 4;
    glint(c, x, y, scale * (6 + 6 * pulse), "#ffb329");
    dot(c, x, y, (2 + pulse) * scale, "#ffffe4");
  }
}

function stars(c, id, t) {
  strand(c, u => sin(PI * u) * sin(tau * u - t) * 6, 1.7, ["#663016", "#ed8d2a", "#fff6c5"]);
  constellation(c, dipper.map(([x, y], i) => [126 + x * 2.58, (y - 3) * .6 + sin(i - t) * 1.5]), t, .92);
}

function starBlade(c, id, t) {
  sword(c, amber);
  glint(c, 13, 0, 12 + 3 * sin(t), "#ffa425");
  for (const s of [-1, 1]) glint(c, -14, s * 9, 5, "#fff196");
}

function starMark(c, id, p) {
  const u = flash(c, p, "#ffb738");
  at(c, 0, 0, -.8 + .54 * u, () => {
    c.scale(.4 + .83 * u, .4 + .83 * u);
    constellation(c, dipper, p * tau, 1.22);
  });
}

// 持瑤琴. The seven strings flex by different harmonics behind a moving bridge.
function zither(c, id, t) {
  for (let i = -3; i <= 3; ++i) {
    const y = u => sin(PI * u) * (i * 4.2 + 4 * sin((7 + abs(i) * 3) * u - t + i * .67));
    brush(c, 0, 256, "#099c7380", y, u => 2.7 * sin(PI * u), 96);
    brush(c, 0, 256, i === 0 ? "#fff9b5" : i % 2 ? "#abffda" : "#4cefb1", y, () => i ? .72 : 1.2, 96);
    const u = (t / tau + (i + 3) * .032) % 1;
    glint(c, u * 256, y(u), 5 * sin(PI * u) + .01, "#fff78c");
  }
  for (let j = 0; j < 3; j++)
    at(c, 59 + 68 * j, 0, .14, () => {
      for (const s of [-1, 1]) dot(c, 0, s * (9 + sin(j - t)), 2, "#ffe192");
    });
}

function pluck(c, id, t) {
  glow(c, 0, 0, 27, 20, "#2fffb7");
  for (const s of [-1, 1]) {
    for (let i = 0; i < 3; ++i)
      crescent(c, 0, 0, s > 0 ? 0 : PI, 10 + 6 * i + sin(t - i), 1.9, 1.8,
        ["#15be89", "#beffe6"]);
  }
  shard(c, -7, 0, 14, 13, 0, ["#ffb534", "#ffffd7", "#ffc362", "#c77724"]);
  dot(c, 0, 0, 3, "#fffed6");
}

function resonance(c, id, p) {
  flash(c, p, "#51ffc4");
  for (let i = 0; i < 3; i++) {
    const u = p - i * .12;
    if (u < 0) continue;
    for (const s of [-1, 1]) {
      const r = 8 + 57 * (1 - (1 - u) ** 2);
      crescent(c, 0, 0, s < 0 ? PI : 0, r, 1.78, 2.6 * (1 - u), ["#1eb788", "#cbffe8"]);
      glint(c, r * s, 0, 7 * (1 - u), "#fff7ac");
    }
  }
}

// 陰陽倒亂刃. Alternating hooked edges turn against the direction of travel.
function hook(c, s) {
  const colors = s > 0 ? scarlet : pearl;
  shape(c, "M-19 4 Q0 -16 21 -3 Q6 -5 -5 8 Q-12 6 -19 4 Z", colors[1], colors[0]);
  shape(c, "M-19 4 Q0 -16 21 -3 Q3 -10 -11 4 Z", colors[2]);
  shape(c, "M-16 3 L-10 5 L-14 9 L-21 6 Z", "#f3b349");
}

function reversedBlades(c, id, t) {
  for (const s of [-1, 1]) {
    strand(c, u => s * 6 * sin(PI * u) * cos(3 * PI * u - t), 3.1, s > 0 ? scarlet : pearl);
  }
  for (let i = 0; i < 8; i++) {
    const s = i % 2 ? -1 : 1;
    const x = (i + .5) * 32 + s * 4 * sin(t);
    at(c, x, s * (8 + 2 * cos(t - i)), (s < 0 ? PI : 0) + .29 * sin(t + i),
      () => { c.scale(.88, .88); hook(c, s); });
  }
}

function bladeWheel(c, id, t) {
  glow(c, 0, 0, 24, 23, "#ef285d");
  for (const s of [-1, 1])
    at(c, 0, s * (10 + 2 * cos(t)), s > 0 ? PI : 0, () => hook(c, s));
  dot(c, 0, 0, 4, "#ffe391");
}

function bladeSplit(c, id, p) {
  const u = flash(c, p, "#ff385a");
  for (const s of [-1, 1]) {
    const a = (s > 0 ? PI : 0) + 3.7 * u;
    const r = 12 + 35 * u;
    crescent(c, 0, 0, a - 1, r, 2.6, 4, (s > 0 ? scarlet : pearl).slice(1));
    at(c, r * cos(a), r * sin(a), a + PI / 2, () => hook(c, s));
  }
}

// 銀索金鈴. Twist the strands around one another, with red binding and a split bell.
function bell(c, angle) {
  at(c, 0, 0, angle, () => {
    const g = c.createLinearGradient(-13, 0, 13, 0);
    for (const [pos, color] of [[0, "#8f3809"], [.17, "#ffb432"], [.36, "#fff9b5"], [.66, "#ed9524"], [1, "#843209"]])
      g.addColorStop(pos, color);
    shape(c, "M-5 -10 Q-5 -19 0 -19 Q6 -19 5 -10 Z", "#682416", "#ffcb54");
    shape(c, "M-12 6 Q-9 3 -9 -4 Q-8 -13 0 -13 Q8 -13 9 -4 Q9 3 12 6 Q0 11 -12 6 Z", g, "#ffde79");
    shape(c, "M-14 7 Q0 10 14 7 L14 11 Q0 16 -14 11 Z", "#7c3010", "#ffe187");
    dot(c, 0, 12, 3.4, "#ffb231");
    shape(c, "M-10 -14 L-2 -16 L1 -13 L11 -16 L8 -10 L1 -12 L-9 -10 Z", "#e32921", "#ff8553");
    dot(c, -4, -6, 2, "#ffffec");
  });
}

function cord(c, id, t) {
  const y = u => sin(u * PI) * 8 * sin(tau * u - t);
  strand(c, y, 3.2, pearl);
  for (const s of [-1, 1])
    brush(c, 0, 256, s > 0 ? "#ffffff" : "#91b1cf", u => y(u) + s * 3.4 * sin(u * 78 - t),
      u => 1.24 + .35 * cos(78 * u - t), 240);
  for (let i = 0; i < 3; i++) {
    const u = .18 + i * .32;
    at(c, 256 * u, y(u), i === 1 ? PI : 0, () => {
      c.translate(0, 6);
      c.scale(.52, .52);
      bell(c, .38 * sin(t + i));
    });
  }
}

function chime(c, id, t) {
  glow(c, 0, 0, 24, 21, "#ffa921");
  bell(c, .47 * sin(t));
  glint(c, -7, 1, 5 + 2 * sin(t), "#ffe37d");
}

function ringBell(c, id, p) {
  const u = flash(c, p, "#ffbc3d");
  for (const s of [-1, 1]) {
    const a = s < 0 ? PI : 0;
    for (let i = 0; i < 3; ++i)
      crescent(c, 0, 0, a, 6 + 34 * u + i * 8, .82 + .25 * i, 2.1, i === 1 ? pearl.slice(1) : amber.slice(1));
  }
  bell(c, sin(p * 15) * (1 - p));
}

// Shared star art. Starlight travels back toward the caster while the tip advances.
const night = ["#100a36", "#39209b", "#9997ff"];
function drain(c, id, t) {
  strand(c, () => 0, 7, night);
  for (const s of [-1, 1])
    strand(c, u => s * sin(PI * u) * (10 + 5 * sin(10 * u + t)), 2.5, night);
  for (let i = 0; i < 13; ++i) {
    const u = (2 + i / 13 - t / tau) % 1;
    const y = (i % 2 ? 1 : -1) * sin(PI * u) * (6 + 9 * cos(i + t));
    c.globalAlpha = sin(PI * u);
    brush(c, 256 * u, 36, "#abafff", k => y * (1 - k), k => 1.5 * (1 - k));
    glint(c, 256 * u, y, 4 + i % 4, "#988cff");
  }
}

function vortex(c, id, t) {
  glow(c, 0, 0, 26, 23, "#6447ff");
  dot(c, 0, 0, 12, "#06021c");
  for (let i = 0; i < 3; ++i) {
    const a = tau * i / 3 - t;
    crescent(c, 0, 0, a, 12, 2.3, 2.4, ["#6044ee", "#d5e8ff"]);
    glint(c, 17 * cos(a), 17 * sin(a), 5, "#cbbdff");
  }
}

function collapse(c, id, p) {
  flash(c, p, "#7856ff");
  const size = .32 + .66 * (1 - p);
  at(c, 0, 0, 0, () => { c.scale(size, size); vortex(c, id, p * tau); });
  for (let i = 0; i < 9; ++i) {
    const a = tau * i / 9 - 4 * p;
    const r = (48 + 9 * cos(i * 3)) * (1 - p);
    crescent(c, 0, 0, a + .43, r, .86, 2 * (1 - p), night.slice(1));
    glint(c, r * cos(a), r * sin(a), 7 * (1 - p), "#978aff");
  }
}

// 吸星大法. The mesh bends this taper along the return arc, with the spark at the right edge.
function siphonTrail(c, id, t) {
  const light = c.createLinearGradient(0, -17, 0, 17);
  for (const [y, color] of [[0, "#ff820000"], [.28, "#ff95003a"], [.44, "#ffb126dd"],
                            [.5, "#fffaba"], [.56, "#ffb126dd"], [.72, "#ff95003a"], [1, "#ff820000"]])
    light.addColorStop(y, color);
  c.fillStyle = light;
  c.fillRect(0, -17, 256, 34);
  for (const side of [-1, 1]) {
    brush(c, 0, 256, "#ffcb57bb",
      u => side * (5 + 3 * sin(8 * u - t)) * sin(PI * u), u => .85 * sin(PI * u), 72);
  }
  brush(c, 0, 256, "#fffbd4", () => 0, u => .25 + 1.35 * u);
  for (let i = 0; i < 8; ++i) {
    const u = (i + t / tau) / 8;
    const y = (i % 2 ? 1 : -1) * (7 + 7 * sin(11 * i + t)) * sin(PI * u);
    glow(c, u * 256, y, 4, 2.6, "#ffce63");
    dot(c, u * 256, y, 1.3 * sin(PI * u), "#fff9c2");
  }
  c.globalCompositeOperation = "destination-in";
  const fade = c.createLinearGradient(0, 0, 256, 0);
  fade.addColorStop(0, "#ffffff00");
  fade.addColorStop(.72, "#ffffff");
  c.fillStyle = fade;
  c.fillRect(0, -24, 256, 48);
}

function siphonStar(c, id, t) {
  const pulse = 1 + .09 * sin(t);
  c.scale(pulse, pulse);
  glow(c, 0, 0, 20, 19, "#ff8b12");
  glow(c, 0, 0, 11, 11, "#ffc336");
  glow(c, 0, 0, 23, 3.2, "#ffe984");
  at(c, 0, 0, PI / 4 + .15 * cos(t), () => {
    glint(c, 0, 0, 6.4, "#ffb728");
  });
  shape(c, "M0 -13 Q1 -1 11 0 Q1 1 0 13 Q-1 1 -11 0 Q-1 -1 0 -13 Z", "#fff7af");
  glow(c, 0, 0, 5, 5, "#ffffd7");
  dot(c, 0, 0, 2.8, "#ffffff");
}

// 逆運真經. Reverse the flow through warm, seal-like meridian knots.
const cinnabar = ["#761b19", "#f35d27", "#ffdb8a"];
function meridians(c, id, t) {
  for (const s of [-1, 1]) {
    const bend = u => s * sin(PI * u) * (8 + 5 * cos(8 * PI * u + t));
    strand(c, bend, 3.3, s > 0 ? cinnabar : amber);
    for (let i = 0; i < 5; i++) {
      const u = (i + 1 - t / tau) / 5;
      const x = u * 256, y = bend(u);
      at(c, x, y, s * PI / 4, () => {
        c.globalAlpha = sin(PI * u);
        shape(c, "M-5 -5 H5 V5 H-5 Z", "#a63019", "#ffcb71");
        shape(c, "M-2 -2 H2 V2 H-2 Z", "#fffbc9");
      });
    }
  }
}

function seal(c, id, t) {
  glow(c, 0, 0, 25, 22, "#ff6825");
  at(c, 0, 0, PI / 4 - t, () => {
    shape(c, "M-12 -12 H12 V12 H-12 Z", "#932813", "#ffcc72");
    shape(c, "M-9 -9 H9 V9 H-9 V-5 H5 V5 H-5 V-1 H1 V2 H-2 V3 H3 V-3 H-7 V7 H7 V-7 H-9 Z", "#ffebaa");
  });
}

function unwind(c, id, p) {
  const u = flash(c, p, "#ff7935");
  for (let i = 0; i < 4; ++i) {
    at(c, 0, 0, i * PI / 2 - u * 1.64, () => {
      c.translate(6 + u * 32, 0);
      c.scale(.66, .66);
      seal(c, id, u);
    });
  }
}

// 九陰神功. Nine pale, hooked talons turn over a deep violet wake.
function talons(c, id, t) {
  strand(c, u => 5 * sin(PI * u) * cos(12 * u - t), 6, violet);
  for (let i = 0; i < 9; i++) {
    const s = i % 2 ? 1 : -1, x = 21 + 26.5 * i + sin(t + i) * 4;
    at(c, x, 0, 0, () => {
      c.scale(1, s * (.83 + .16 * sin(t - i)));
      shape(c, "M-16 0 Q-9 -23 16 -20 Q0 -16 -2 3 Z", "#7f35c8", "#f0c6ff");
      shape(c, "M-12 -5 Q-5 -19 16 -20 Q2 -17 -5 -5 Z", "#fffaff");
    });
  }
}

function moon(c, id, t) {
  glow(c, 0, 0, 25, 23, "#a350ff");
  for (let i = 0; i < 3; i++) {
    const a = i * tau / 3 - .25 * sin(t);
    at(c, 0, 0, a, () => {
      shape(c, "M-8 -5 Q4 -26 20 -6 Q8 -13 3 2 Z", "#913dea", "#f7d7ff");
      shape(c, "M-5 -6 Q6 -23 20 -6 Q9 -15 -5 -6 Z", "#ffffff");
    });
  }
  glint(c, 0, 0, 8, "#e9afff");
}

function rake(c, id, p) {
  const u = flash(c, p, "#ae54ff");
  for (let i = 0; i < 9; ++i) {
    const angle = i * tau / 9 + u;
    at(c, 0, 0, angle, () => {
      const start = 4 + 27 * u;
      leaf(c, start, 0, .65 - u * .8, 18 + 15 * sin(PI * p), 5 * (1 - p), violet);
      leaf(c, start + 4, 0, .65 - u * .8, 14 + 15 * sin(PI * p), 2.5 * (1 - p), pearl);
    });
  }
}

// 天山六陽掌 陰陽逆轉. Warm Yang-gold and frost-cyan Yin strands braid along the transfer arc.
function sixYangTrail(c, id, t) {
  const light = c.createLinearGradient(0, -17, 0, 17);
  for (const [y, color] of [[0, "#ff681400"], [.24, "#ff781c42"], [.42, "#ffae36dd"],
                            [.5, "#fff8cf"], [.58, "#52dcffdd"], [.76, "#20a8d842"], [1, "#1480b800"]])
    light.addColorStop(y, color);
  c.fillStyle = light;
  c.fillRect(0, -17, 256, 34);
  brush(c, 0, 256, "#ffb844cc",
    u => (5.2 + 3.2 * sin(8 * u - t)) * sin(PI * u), u => 1.05 * sin(PI * u), 72);
  brush(c, 0, 256, "#72ecffcc",
    u => -(5.2 + 3.2 * sin(8 * u - t)) * sin(PI * u), u => 1.05 * sin(PI * u), 72);
  brush(c, 0, 256, "#fffbe0", () => 0, u => .3 + 1.35 * u);
  for (let i = 0; i < 8; ++i) {
    const u = (i + t / tau) / 8;
    const yin = i % 2 === 1;
    const y = (yin ? -1 : 1) * (6.5 + 6.5 * sin(11 * i + t)) * sin(PI * u);
    glow(c, u * 256, y, 4.2, 2.7, yin ? "#68eaff" : "#ffba42");
    dot(c, u * 256, y, 1.3 * sin(PI * u), yin ? "#e6ffff" : "#fff9c8");
  }
  c.globalCompositeOperation = "destination-in";
  const fade = c.createLinearGradient(0, 0, 256, 0);
  fade.addColorStop(0, "#ffffff00");
  fade.addColorStop(.72, "#ffffff");
  c.fillStyle = fade;
  c.fillRect(0, -24, 256, 48);
}

function sixYangSeal(c, id, t) {
  const pulse = 1 + .09 * sin(t);
  c.scale(pulse, pulse);
  glow(c, 0, 0, 21, 19, "#ff7e1c");
  glow(c, 0, 0, 14, 14, "#4ae0ff");
  glow(c, 0, 0, 22, 3.4, "#ffe488");
  at(c, 0, 0, PI / 4 + .35 * t, () => {
    shape(c, "M-8 -8 H8 V8 H-8 Z", "#2abbe8", "#d8ffff");
  });
  at(c, 0, 0, -.25 * t, () => {
    shape(c, "M0 -13 Q1.3 -1.3 11 0 Q1.3 1.3 0 13 Q-1.3 1.3 -11 0 Q-1.3 -1.3 0 -13 Z", "#fff4a8");
  });
  glow(c, 0, 0, 5.5, 5.5, "#ffffff");
  dot(c, 0, 0, 2.8, "#ffffff");
}

// 北冥神功 北冥傳功. Cerulean-jade inner qi streams along the transfer arc with a luminous star pearl.
function beimingTrail(c, id, t) {
  const light = c.createLinearGradient(0, -17, 0, 17);
  for (const [y, color] of [[0, "#1268c400"], [.26, "#1f98e042"], [.44, "#4ce8efdd"],
                            [.5, "#f0ffff"], [.56, "#4ce8efdd"], [.74, "#1f98e042"], [1, "#1268c400"]])
    light.addColorStop(y, color);
  c.fillStyle = light;
  c.fillRect(0, -17, 256, 34);
  for (const [side, color] of [[-1, "#84fff4cc"], [1, "#fff4b8b8"]]) {
    brush(c, 0, 256, color,
      u => side * (5 + 3.2 * sin(8 * u - t)) * sin(PI * u), u => .95 * sin(PI * u), 72);
  }
  brush(c, 0, 256, "#f4ffff", () => 0, u => .3 + 1.4 * u);
  for (let i = 0; i < 8; ++i) {
    const u = (i + t / tau) / 8;
    const y = (i % 2 ? 1 : -1) * (7 + 7 * sin(11 * i + t)) * sin(PI * u);
    glow(c, u * 256, y, 4.2, 2.8, i % 3 ? "#62f2f0" : "#ffe994");
    dot(c, u * 256, y, 1.35 * sin(PI * u), "#f4ffff");
  }
  c.globalCompositeOperation = "destination-in";
  const fade = c.createLinearGradient(0, 0, 256, 0);
  fade.addColorStop(0, "#ffffff00");
  fade.addColorStop(.72, "#ffffff");
  c.fillStyle = fade;
  c.fillRect(0, -24, 256, 48);
}

function beimingOrb(c, id, t) {
  const pulse = 1 + .09 * sin(t);
  c.scale(pulse, pulse);
  glow(c, 0, 0, 21, 19, "#1c98e8");
  glow(c, 0, 0, 12, 12, "#5ff4eb");
  glow(c, 0, 0, 24, 3.2, "#c6ffff");
  at(c, 0, 0, PI / 4 + .18 * cos(t), () => {
    glint(c, 0, 0, 6.8, "#86f8ff");
  });
  shape(c, "M0 -13 Q1.1 -1.1 11.5 0 Q1.1 1.1 0 13 Q-1.1 1.1 -11.5 0 Q-1.1 -1.1 0 -13 Z", "#e6ffff");
  glow(c, 0, 0, 5.5, 5.5, "#fffce0");
  dot(c, 0, 0, 3.0, "#ffffff");
}

const families = {
  346: [sixYangTrail, sixYangSeal],
  677: [siphonTrail, siphonStar],
  681: [beimingTrail, beimingOrb],
  489: [cord, chime, ringBell],
  285: [drain, vortex, collapse],
  241: [meridians, seal, unwind],
  493: [talons, moon, rake],
  305: [twin, polarity, crossing],
  689: [shenmenTrail, shenmenTip, shenmenBurst],
  370: [stars, starBlade, starMark],
  485: [zither, pluck, resonance],
  557: [reversedBlades, bladeWheel, bladeSplit],
  245: [flick, pebble, ricochet],
  374: [phantom, finger, puncture],
  338: [tremor, thunderTip, thunderCut],
  378: [ribbon, ribbonTip, ribbonBurst],
  394: [ribbon, ribbonTip, ribbonBurst],
  481: [ribbon, null, ribbonBurst],
};

function link(c, id, t) { families[id][0](c, id, t); }
function spark(c, id, t) {
  c.translate(32, 0);
  families[id][1](c, id, t);
}
function impact(c, id, p) { families[id][2](c, id, p); }
module.exports = { link, spark, impact, shenmenCast };
