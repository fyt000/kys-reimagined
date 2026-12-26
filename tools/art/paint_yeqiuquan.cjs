// 野球拳. Bake the spinning mesh separately from the splash so it stays
// round in every view. All directional brushes point along the strike's +X.
const { createCanvas } = require("@napi-rs/canvas");
const { mkdirSync, writeFileSync } = require("node:fs");
const { join } = require("node:path");
const { baseSheet, brush, dot, glow, random } = require("./paint_brushes.cjs");
const { at, clamp, open, stroke, arc, gradient } = require("./impact_brushes.cjs");
const { render } = require("./paint_baseball.cjs");
const { sin, cos, abs, PI } = Math;
const tau = PI * 2;
const silver = ["#413f4a", "#9998a0", "#dededf", "#fffffc"];
const pearl = ["#796759", "#e4cda1", "#fff5cf", "#ffffff"];

function flash(c, x, y, r) {
  glow(c, x, y, r * 1.3, r * 1.3, "#fff0c4");
  for (const a of [0, PI / 2]) {
    at(c, x, y, a, () => brush(c, -r, 2 * r, "#ffffff", () => 0, u => r * .17 * (1 - abs(2 * u - 1)) ** 4));
  }
}

function drop(c, x, y, a, r, stretch) {
  at(c, x, y, a, () => {
    c.scale(r, r);
    c.beginPath();
    c.moveTo(-stretch, 0);
    c.bezierCurveTo(-1, -.3, -.35, -1.36, .57, -.84);
    c.bezierCurveTo(1.57, -.16, .68, 1.37, -.34, .81);
    c.quadraticCurveTo(-1, .28, -stretch, 0);
    c.fillStyle = gradient(c, 0, -1, 0, 1, ["#fffdf2", "#b3adb0", "#6c6976", "#faf6de"]);
    c.fill();
    dot(c, .13, -.36, .41, "#ffffff");
  });
}

// Overlapping slivers leave gaps between the streamers. The centre line
// stays on the fighter's hand even as the outer two curl away.
function wake(c, t) {
  const rng = random(109), lift = open(t);
  glow(c, -9, 0, 37, 27, "#ffdb95");
  for (const s of [-1, 1]) {
    const length = 62 - 24 * lift + 4 * s;
    for (let i = 0; i < 8; ++i) {
      const bend = 3 + rng() * 6, y = 3 + rng() * 14;
      const path = u => [14 - (length + 8 * (i % 3)) * u,
        s * (y * sin(1 + 1.26 * u) + bend * sin(6 * u - 4 * t + i) * u)];
      stroke(c, i % 3 ? silver : pearl, path, (i % 3 ? 1.18 : .49) * (1 - .64 * t));
    }
    stroke(c, silver, u => [20 - 74 * u, s * (7 + 16 * sin(2.61 * u) - 6 * sin(u * 6 + 5 * t))], 1.45 - t);
    for (let i = 0; i < 52; ++i) {
      const u = (rng() + t * .75) % 1, w = .3 + rng() ** 4 * 1.05;
      const x = -length * u, y = s * (3 + rng() * 23) + sin(6 * u + t * 5) * 5;
      dot(c, x, y, w * sin(PI * u), i % 3 ? "#fffef4ce" : "#ffdf96");
    }
  }
  for (let i = 0; i < 3; ++i) {
    const a = t * 3 + i * 2.1;
    arc(c, pearl, -20 + t * 25, 0, 10 + 9 * t, 29 - 4 * t, a, 2.5, 1.06);
  }
}

// Draw the ridged edge of a torn sheet of spray. The same peaks drive
// the dark undersides, pale reflected faces and hairline highlights.
function crown(c, t) {
  const rng = random(8);
  const r = 6 + 26 * open(t);
  const teeth = Array.from({ length: 23 }, () => 2 + 9 * rng() ** 2);
  function band(inner, outer, color) {
    c.beginPath();
    for (const edge of [inner, outer]) {
      for (let j = 0; j <= 368; ++j) {
        const k = edge === inner ? j : 368 - j, a = tau * k / 368;
        const ripple = 2.4 * sin(5 * a + t) + 1.5 * sin(13 * a - 2 * t);
        const spike = teeth[Math.floor(k / 16) % 23] * (1 - abs(k % 16 - 8) / 8) ** 3;
        const d = r + ripple + edge * (spike + 3) * (1 - t);
        c.lineTo(d * cos(a), d * sin(a));
      }
    }
    c.closePath();
    c.fillStyle = color;
    c.fill();
  }
  band(-.64, 1, "#59566076");
  band(-1.05, .7, "#e5e1db9b");
  band(-1.35, -.43, "#fffef5dd");
}

// Jet tips lead the fine droplets. The longer jets break into uneven
// hooked plumes and the thin ones stretch into sharp, straight needles.
function jet(c, angle, length, width, curl, t) {
  const front = 16 + (length - 16) * open(t * 1.69), back = front * (.04 + .92 * t ** 1.7);
  at(c, 0, 0, angle, () => {
    const y = u => curl * u * (1 - u) * 10;
    const w = u => width * (1 - t) * (1 - u) ** 1.8 * (1 + .21 * sin(17 * u + angle * 8));
    brush(c, back, front - back, gradient(c, back, 0, front, 0,
      ["#ffffff00", "#655f6a", "#757581bf", "#73717f48"]), y, w);
    brush(c, back, front - back, gradient(c, back, 0, front, 0,
      ["#ffffff", "#fffcf2", "#f5efe9dd", "#ffffff"]), u => y(u) - .37 * w(u), u => w(u) * .53 + .17);
    if (width > 3) drop(c, front, 0, -.26 * curl, width * .3 * (1 - t), 5);
  });
}

function impact(c, p) {
  // A narrow shock at the leading edge keeps both seams visible for the
  // first beats. The white spray then overtakes the spinning ball.
  const t = clamp((p - .18) / .82), rng = random(685);
  const burst = 1 - clamp(t * 2.6);
  if (burst > 0) {
    const w = 5 + 13 * open(p * 3);
    glow(c, 6, 0, w, w * 1.6, "#fff5d4");
    flash(c, 5, 0, (8 + 19 * open(p * 3)) * burst);
    dot(c, 0, 0, 3 * burst, "#fffffc");
    for (let i = 0; i < 3; ++i)
      arc(c, i === 1 ? pearl : silver, 2, 0, 6 + 7 * p + 2 * i, 16 + p * 38, 0, 3.5, burst * (.43 + .23 * i));
  }
  if (p < .18) return;
  c.save();
  c.translate(3 - 6 * t, 0);
  c.scale(.53 + .47 * open(t * 1.8), 1);
  c.globalAlpha = (1 - t) ** 1.6;
  crown(c, t);
  c.globalAlpha = 1 - t * t;
  for (let i = 0; i < 41; ++i) {
    const a = (i + rng() * .95) * tau / 41;
    jet(c, a, 22 + 24 * rng(), i % 4 ? .8 + rng() * 3 : 4 + rng() * 3, .93 * sin(7 * a), t);
  }
  if (t < .45) flash(c, 0, 0, 19 * (1 - t / .45));
  for (const [i, a] of [.25, 1.15, 2.88, 4.8, 5.57].entries()) {
    const d = 8 + (17 + 9 * rng()) * open(t);
    at(c, d * cos(a), d * sin(a), a, () => {
      c.scale(.4 + .65 * open(t), .5 + .5 * open(t));
      const path = u => {
        const turn = u * u * (3.4 + 2.4 * t + sin(7 * a)), r = 11 - 8 * u;
        return [18 * u - 7 + r * sin(turn), (i % 2 ? 1 : -1) * (4 - r * cos(turn))];
      };
      stroke(c, silver, path, (2.6 + sin(a * 3)) * (1 - t), -.57);
      stroke(c, pearl, u => [path(u)[0] + 1.6, path(u)[1]], .51 * (1 - t));
    });
  }
  for (let i = 0; i < 160; ++i) {
    const a = tau * rng(), r = 7 + (13 + 23 * rng()) * open(t * 1.25);
    const x = r * cos(a), y = r * sin(a) + 3 * t * t;
    const size = (.38 + 1.4 * rng() ** 4) * (1 - .62 * t);
    if (i % 7 === 0) drop(c, x, y, a, size * 1.16, 3);
    else dot(c, x, y, size, i % 2 ? "#fffffa" : "#fff0cbcd");
  }
  c.restore();
}

function paintKey(c, phase, key) {
  const t = key / 3;
  if (phase === 1) {
    // Equipment conversions have a 16-frame loop and a wide flight canvas.
    const a = key * PI / 16;
    c.translate(79, 0);
    c.save();
    c.translate(-24, 0);
    c.scale(1.8, .83);
    wake(c, .5 - .48 * cos(2 * a));
    c.restore();
    c.drawImage(render(a, .22 * sin(2 * a)), -28, -33, 56, 66);
  } else if (phase === 2) {
    impact(c, key / 4);
  } else {
    const r = phase === 3 ? 13 + 21 * t : 33 - 24 * t;
    const rng = random(109);
    for (let i = 0; i < 69; ++i) {
      const a = i * 2.4 + t, d = r * (.45 + .75 * rng());
      const x = d * cos(a), y = d * sin(a);
      if (i % 12 === 0) flash(c, x, y, 4);
      else dot(c, x, y, .5 + rng() * 1.35, i % 2 ? "#ffffff" : "#ffebbe");
    }
    for (const s of [-1, 1]) arc(c, pearl, 0, 0, r, r, s * PI / 2 + t, 2.25, 1.7);
    if (phase === 0) glow(c, 0, 0, 25, 25, "#fff1bd");
  }
}

function strikes(dir) {
  for (let i = 0; i < 14; ++i) {
    const t = i / 14;
    const ball = render(.32 - t * PI, .23 * sin(t * tau), open((t - .44) / .56));
    writeFileSync(join(dir, "685-emblem-" + i + ".png"), ball.toBuffer("image/png"));
  }
  for (let i = 0; i < 10; ++i) {
    const layer = createCanvas(480, 336), c = layer.getContext("2d");
    c.scale(4, 4);
    c.translate(78, 42);
    wake(c, i / 9);
    writeFileSync(join(dir, "685-strike-" + i + ".png"), layer.toBuffer("image/png"));
  }
}

module.exports = { strikes, impact };
if (require.main === module) {
  const dir = process.argv[2];
  mkdirSync(dir, { recursive: true });
  writeFileSync(join(dir, "eft685.png"), baseSheet((c, phase, key) => paintKey(c, phase, phase === 1 ? key * 4 : key)));
  writeFileSync(join(dir, "eft685-flight.png"), baseSheet(paintKey, true));
}
