// One-shot contact art. +X is the incoming velocity, (0, 0) is the existing hit.
const { createCanvas, loadImage } = require("@napi-rs/canvas");
const { writeFileSync } = require("node:fs");
const { join } = require("node:path");
const { dot, glow, shard } = require("./paint_brushes.cjs");
const {
  clamp, open, at, gradient, stroke, cut, arc, petal,
  jade, gold, pearl, steel, night, scarlet, ruby, ice, pine, flame, ink, silk, mist, surf,
} = require("./impact_brushes.cjs");
const { PI, sin, cos, abs, max, min } = Math;

// Two deflected glints on the meridian, with room for the ray to pass through.
function meridian(c, p) {
  const t = open(p), press = 1 - p;
  const a = -1.24 + .28 * t;
  cut(c, jade, a, 76 + 20 * t, 7.4 * press ** 2, 5);
  at(c, 0, 0, a, () => {
    for (let i = 0; i < 2; i++) {
      c.scale(-1, -1);
      const r = 5 + t * 17;
      stroke(c, jade, u => [r + u * (31 - 12 * t), 6 + 12 * t + u * (19 - 15 * u)],
        (i ? 4.1 : 3.1) * press, -.48);
      shard(c, 9 + t * 16, -9 - t * 12, 12 * press, 2.9 * press, -9 * press, jade);
    }
  });
  glow(c, 0, 0, 23 * press, 14 * press, "#6dffb9");
  cut(c, jade, .02, 56, 3.8 * press ** 4, 0);
}

// Fold the two lips of the violet vortex inward around a sliver of warm light.
function eclipse(c, p) {
  const t = open(p), r = 23 + 13 * t;
  at(c, 0, 0, -.82 + t * 1.62, () => {
    for (let i = 0; i < 2; i++) {
      c.rotate(PI);
      stroke(c, night, u => {
        const a = u * 3.7 + p * .64, d = r * (1.28 - .99 * u);
        return [d * cos(a), d * sin(a) * .72];
      }, (i ? 10.1 : 6.4) * (1 - p) ** 1.5, .18);
      arc(c, gold, 0, 0, r * 1.2, r * .87, 1.2, 2, 1.8 * (1 - p));
      at(c, r * .96, r * .54, .5, () => {
        shard(c, -5, 0, 10, 3.5, 0, gold);
        dot(c, 0, 0, 1.9, "#fff9e8");
      });
    }
    glow(c, 0, 0, 19 * (1 - p), 12 * (1 - p), "#ffa87e");
    cut(c, pearl, -.16, 35 * (1 - p), 5 * (1 - p) ** 3, 1);
  });
}

// The reflected edges shear across the passing blades. A quick brass chip
// breaks off each side as the cuts open into a narrow negative space.
function shears(c, p) {
  const t = open(p), w = 1 - p;
  at(c, 0, 0, -1.41 + t * .19, () => {
    for (const s of [-1, 1]) {
      at(c, 0, s * 13 * t * t, s * (.71 - t * .93), () => {
        c.scale(1, s);
        cut(c, steel, 0, 79 + 11 * t, 5.8 * w ** 1.7, 9);
        cut(c, gold, -.09, 43, 2.2 * w ** 2, 3, -7, 4);
      });
      at(c, s * (14 + 18 * t), s * (6 + 19 * t), s * .46, () => {
        shard(c, -5, 0, 11 * w, 2.7 * w, 1, gold);
      });
    }
  });
}

// A compressed gold front splits into two half-moons along the beam.
function pressure(c, p, palette) {
  const t = open(p), w = 1 - p;
  arc(c, palette, -18 + 13 * t, 0, 21 + 8 * t, 31 + 13 * t, .1, 3.78, 7.1 * w ** 1.6);
  arc(c, palette, -16 + 3 * t, 0, 10 + 7 * t, 21 + 16 * t, -.6, 2.65, 3.2 * w);
  glow(c, 1, 0, 31 * w, 17 * w, palette[2]);
  cut(c, palette, 0, 71 + 12 * t, 4.9 * w ** 3, .5);
}

function palm(c, p) {
  const t = open(p);
  for (const sign of [-1, 1]) {
    c.scale(1, -1);
    const reach = sign < 0 ? 36 : 29;
    stroke(c, pearl, u => [3 + t * 18 - u * (36 + 10 * t) + 8 * sin(PI * u),
      -(reach + t * 8) * (1 - (1 - u) ** 3)], (1 - p) * 7.1, -.6);
    arc(c, pearl, -13 + t * 19, -9, 9, 10 + t * 4, -1.77, 4.45, 2.9 * (1 - p));
  }
  cut(c, pearl, -1.42, 46, 6.8 * (1 - p) ** 4, -6);
}

// A blade sweeps across its path, leaving a thin sliver of cold metal on
// the inside of the cut. The heel withdraws while the tip opens outward.
function sabre(c, p, color, inside, angle, bow) {
  const t = open(p), w = 1 - p;
  at(c, 0, 0, angle + t * .43, () => {
    const length = 81 + 9 * t;
    const curve = u => [(u - .5) * length, 8 * t - bow * (2 * u - 1) ** 2];
    stroke(c, color, curve, 7.7 * w ** 1.7, .36);
    stroke(c, inside, u => {
      const [x, y] = curve(.1 + u * .83);
      return [x, y - sin(PI * u) * (3 + 9 * t)];
    }, 3.7 * w, .62);
    // A nick of bare metal travels off the back of the cut.
    for (const [x, y, a] of [[-8, 2, -1.95], [9, -12, -1.26]]) {
      at(c, x + t * x, y - t * 20, a + t * .6, () => {
        shard(c, -4, 0, (y > 0 ? 28 : 13) * w, 2.9 * w, 2, inside);
      });
    }
  });
}

// The three prints separate from one incision. Talons curl at the tips,
// sword cuts stay straight and the middle one travels furthest.
function rake(c, p, color, talons, fan) {
  const t = open(p);
  at(c, 0, 0, talons ? -.9 + .32 * t : -.59 - .2 * t, () => {
    for (const n of [-1, 1, 0]) {
      const spread = n * (11 + t * 10);
      cut(c, n === 0 && !talons ? pearl : color, n * fan * (1 + t * .58),
        (n ? 48 : 78) + 14 * t, (n ? 4.4 : 6.1) * (1 - p) ** 1.6,
        talons ? 15 : 2, n * 6, spread);
    }
  });
}

function thrust(c, p, color, flare) {
  const t = open(p), w = 1 - p;
  for (const s of [-1, 1]) {
    at(c, 0, 0, s * -.14, () => {
      c.scale(1, s);
      stroke(c, color, u => [12 + 17 * t - 45 * u, 3 * t + u * (36 + 5 * t) + sin(PI * u) * flare],
        6.9 * w ** 1.5, -.64);
      stroke(c, steel, u => [4 - 16 * u + 11 * t, 9 + t * 11 + 19 * u * u], 2.1 * w);
    });
  }
  cut(c, steel, 0, 73, 5.5 * w ** 2, 0);
}

// Ribbon strands catch and unwind behind the needle.
function thread(c, p, color, tilt) {
  const t = open(p), w = 1 - p;
  at(c, 0, 0, tilt - .22 * t, () => {
    for (const s of [-1, 1]) {
      c.rotate(PI);
      stroke(c, color, u => {
        const a = 4.45 * u - .7 - .83 * t, r = (18 + 12 * t) * (1 - u * .35);
        return [-19 + r * cos(a), (s > 0 ? 12 : 17) * sin(a) + 11 * t];
      }, 3.9 * w, .48);
    }
    cut(c, steel, -.15, 80 + t * 11, 5.7 * w ** 2.8, .6);
  });
}

// Two differently colored arcs slip past each other without a central flash.
function twins(c, p, front, back, angle) {
  const t = open(p);
  at(c, 0, 0, angle + t * .7, () => {
    for (const color of [back, front]) {
      c.rotate(PI);
      stroke(c, color, u => [(u - .5) * 76,
        t * 17 + 17 * sin(1.4 * PI * u + .75) - 1], 7.2 * (1 - p) ** 1.3, .48);
      cut(c, color, -.28, 38, 2.6 * (1 - p), 6.4, 20, 8 + t * 15);
    }
  });
}

function blossom(c, p) {
  const t = open(p);
  for (let i = 0; i < 5; i++) {
    const a = .23 + i * 2 * PI / 5 + .84 * t;
    const radius = 2 + t * (20 + 5 * sin(3 * i));
    petal(c, cos(a) * radius, sin(a) * radius, a + sin(i) * p * 3.1,
      1.23 - .59 * t + .15 * cos(i), .36 + .64 * abs(cos(p * 5 + i * .55)));
  }
  arc(c, silk, 0, 0, 28 + 13 * t, 26 + 9 * t, -.57 + t, 3.38, 3.5 * (1 - p) ** 2);
  dot(c, 0, 0, 4 * (1 - p) ** 3, "#fff7ae");
}

function foliage(c, p, color, angle) {
  const t = open(p);
  at(c, 0, 0, angle + t * .69, () => {
    for (const [a, length, width, spin] of [[-2.9, 28, 6, 1.6], [-1.74, 39, 6, -.8],
      [.19, 32, 7, -1.1], [1.07, 25, 4, 1.3], [2.11, 37, 5, .4]]) {
      const d = t * (24 + 4 * cos(a * 3));
      const roll = .33 + .67 * abs(cos(a * .58 + spin * p * 3));
      at(c, d * cos(a), d * sin(a), a + spin * t, () => {
        const reach = length * (1 - t * .54);
        stroke(c, color, u => [u * reach, -4 * sin(PI * u)], width * roll * .83, -.24);
        stroke(c, pearl, u => [u * reach * .86, -4 * sin(PI * u * .86)], .97 * roll);
      });
    }
    cut(c, angle > 0 ? gold : steel, -.35, 39, 4.3 * (1 - p) ** 3, 2.2);
  });
}

// Pinions split along the quill, then drift apart in the wake.
function pinions(c, p, upper, lower, sweep) {
  const t = open(p);
  const lift = open((p - .085) / .915);
  for (const color of [lower, upper]) {
    c.rotate(PI);
    at(c, 5 * lift, 12 * lift, .61 + sweep * t, () => {
      for (let i = 0; i < 4; i++) {
        const length = (40 - i * 3) * (1 - t * .3);
        stroke(c, color, u => [length * u - i * (5 + t * 3),
          (3 * i + t * 3) * u + (i * 5 + 5) * sin(u * PI * .76)],
        (4.1 - i * .37) * (1 - p), -.28);
      }
      cut(c, pearl, .14, 41, 1.6 * (1 - p), 3, 12, 3);
    });
  }
}

function frost(c, p, count) {
  const t = open(p), w = 1 - p;
  // Each facet has a fixed trajectory. A slower split makes the blue core
  // appear solid for the first samples before the pieces tumble away.
  for (let i = 0; i < count; i++) {
    const a = -1.35 + i * 2 * PI / count + sin(4 * i) * .21;
    const r = (21 + 8 * cos(3 * i)) * open((p - .07) * 1.2);
    at(c, r * cos(a), r * sin(a), a + (i % 2 ? t : -t) * 1.25, () => {
      const length = (31 + 8 * cos(i * 2)) * (1 - .68 * t);
      const width = (6.5 + 2 * cos(i)) * (1 - p * .78);
      shard(c, -2, 0, length, width, 3, [ice[0], ice[3], ice[2], ice[1]]);
      shard(c, -2, 0, length * .87, width * .38, 3, [ice[1], ice[2], ice[3], ice[3]]);
    });
  }
  cut(c, ice, count === 3 ? -.4 : -1.02, count === 3 ? 79 : 35, 5.8 * w ** 3, 0);
}

function bramble(c, p, poison) {
  const t = open(p), color = poison ? mist : ruby;
  at(c, 0, 0, .35 + t, () => {
    for (let i = 0; i < 3; i++) {
      c.rotate(PI * 2 / 3);
      const x = t * 14;
      stroke(c, color, u => [x + 33 * u, 12 * u * u - 4 * sin(u * PI)], 6.5 * (1 - p), -.4);
      for (const n of [1, 2]) {
        at(c, x + 11 * n, n * 3 - 3, 1.24 + .32 * n, () => {
          shard(c, -1, 0, 16 * (1 - p), 4 * (1 - p), 3, color);
          if (poison && n === 1) {
            const drop = 16 + t * 9;
            dot(c, drop, 3, 3.4 * (1 - p), "#759e25");
            dot(c, drop, 2, 2.3 * (1 - p), "#d9ff6d");
          }
        });
      }
    }
    arc(c, poison ? pine : scarlet, -9, 0, 9 + 16 * t * t, 14 + 13 * t, 0, 3.9, 4.4 * (1 - p) ** 2);
  });
}

function smoke(c, p, color, angle) {
  const t = open(p);
  at(c, 0, 0, angle, () => {
    for (const s of [-1, 1]) {
      c.scale(1, -1);
      const reach = s < 0 ? 15 : 18;
      const x = 2 + 14 * t, y = 12 + t * 9;
      stroke(c, color, u => {
        const a = -.5 * PI + 2.3 * PI * u - t * .92;
        const r = reach * (1 - u * .96);
        return [x + r * cos(a), y + r * sin(a)];
      }, 5.8 * (1 - p), -.55);
      stroke(c, color, u => [x - 40 * u, y * .5 + 9 * sin(5 * u - .61 * t)],
        4.2 * (1 - p), -.44);
    }
    stroke(c, pearl, u => [54 * (u - .5), 5 * sin(u * 2 * PI)], 4.1 * (1 - p) ** 3, .44);
  });
}

// A hook recoils in a tight J, shedding the last links of its green cord.
function hook(c, p) {
  const t = open(p);
  at(c, 0, 0, -.9 + 1.17 * t, () => {
    arc(c, steel, -13 + t * 12, 2, 19 + 9 * t, 26 + 9 * t, .28, 4.23, 8.1 * (1 - p));
    for (const i of [0, 1, 2]) {
      const a = 2.53 + i * .58 + t * .35, r = 22 + 14 * t;
      at(c, r * cos(a), r * sin(a), a + 1.04, () => {
        shard(c, -10, 0, 21 - 7 * t, 6.2 * (1 - p), 1, pine);
      });
    }
    cut(c, jade, -.46, 50, 4.8 * (1 - p) ** 3, -3);
  });
}

// One continuous gold coil contracts around two slipping fangs.
function serpent(c, p) {
  const t = open(p);
  at(c, 0, 0, .64 - 1.45 * t, () => {
    stroke(c, gold, u => {
      const a = u * 6.7, r = 39 - 33 * u - t * 7;
      return [r * cos(a), r * sin(a) * .84];
    }, 6.8 * (1 - p), -.33);
    for (const s of [-1, 1]) {
      cut(c, pearl, -.82, 46 + s * 9, 4.3 * (1 - p) ** 1.8, 7, s * (1 + 18 * t * t), s * (1 + 15 * t * t));
    }
  });
}

function gust(c, p) {
  const t = open(p);
  at(c, 0, 0, -.72 + .9 * t, () => {
    for (const n of [-1, 1, 0]) {
      const r = n * (11 + 16 * t);
      stroke(c, n ? pine : jade, u => [(u - .5) * (n ? 55 : 86) + 7 * n,
        r + (12 + 4 * n) * sin(2 * PI * u - n * .63)], (n ? 4 : 6.6) * (1 - p), .39);
    }
  });
}

function eddy(c, p) {
  const t = open(p);
  at(c, 0, 0, -.59 + t * 1.31, () => {
    for (const tone of [ice, scarlet]) {
      c.rotate(PI);
      const r = 25 + 10 * t;
      stroke(c, tone, u => [r * cos(3.94 * u), (19 - 12 * u) * sin(3.94 * u) + 18 * t],
        6.2 * (1 - p) ** 1.6, -.21);
      arc(c, tone, 0, 0, r + 7, 28 + t * 9, 1.95, 2.33, 2.6 * (1 - p));
      stroke(c, tone, u => [25 * (u - .2), 7 * sin(PI * (u - .2)) + 12 * t * t], 4.4 * (1 - p) ** 2);
    }
  });
}

function tide(c, p, petals) {
  const t = open(p), w = 1 - p;
  at(c, 0, 0, -.38 + t * .29, () => {
    for (let i = -1; i <= 1; i++) {
      const h = i === 0 ? 29 : 18;
      const crest = u => [i * (14 + t * 9) + 30 * u - 9 - 12 * sin(u * PI),
        7 - (h + 10 * t) * sin(u * 2.35) - 4 * t];
      stroke(c, surf, crest, (i === 0 ? 7.2 : 5) * w, -.38);
      stroke(c, ice, u => {
        const [x, y] = crest(u * .74);
        return [x - 4 * sin(PI * u), y + 2];
      }, 1.8 * w);
    }
    const wave = u => [(u - .5) * 83, 6.5 * sin(2 * PI * u) + 14 * t];
    stroke(c, surf, wave, 7.1 * w ** 1.5);
    stroke(c, steel, u => {
      const [x, y] = wave(u);
      return [x + 2, y + 5 + 6 * t];
    }, 2.7 * w);
    if (petals) {
      petal(c, -6 - 10 * t, 2 - 27 * t, -1.89 + t, .82, .9);
      petal(c, 6 + 11 * t, 4 + 10 * t, .56 + t, .65, 1);
    } else {
      for (let i = -1; i <= 1; i++) {
        cut(c, surf, -.63 + .95 * t, 11 * w, 2.4 * w, 1, 9 + 20 * i, (i ? -21 : -32) - t * 12);
      }
    }
  });
}

// Flames bend back around the point of contact. Break the big tongues into
// smaller tongues on the inside of each curl, leaving the outside edge soft.
function combustion(c, p, angle, count) {
  const t = open(p), w = 1 - p;
  at(c, 0, 0, angle, () => {
    const tongues = [[-1.6, 43, 8], [1.9, 38, 7], [3.2, 36, 5.4], [-.55, 22, 4.2], [.94, 26, 5.1]];
    for (const [a, length, width] of tongues.slice(0, count)) {
      at(c, 0, 0, a + .19 * sin(a) * t, () => {
        const tongue = u => [17 * t + length * u * (1 - t * .5),
          4.3 * sin(7.6 * u + a - 3 * p) - 11 * u * u * sin(a) + 2 * sin(u * 15) * t];
        stroke(c, flame, tongue, width * w, -.66);
        stroke(c, gold, u => tongue(u * .63), width * .45 * w ** 2, -.46);
        if (length > 32) {
          stroke(c, flame, u => [13 + t * 13 + 19 * u, -5 - t * 7 + 6 * sin(a + u * 5)], 2.2 * w);
          shard(c, 27 + t * 9, 10 + t * 2, 9 * w, 2.2 * w, -3 * w, gold);
        }
      });
    }
    glow(c, 0, 0, 21 * w, 23 * w, "#ff7c0b");
    arc(c, gold, -11, 0, 13 + 9 * t, 17, .1, 3.8, 5 * w ** 3);
  });
}

// The dragon's overlapping scales flick back in three rows.
function scales(c, p) {
  const t = open(p);
  for (let i = 0; i < 3; i++) {
    const angle = (i - 1) * (.96 + t * .52);
    at(c, 0, 0, angle, () => {
      const x = 12 * t + (i === 1 ? 8 : 0);
      arc(c, gold, x, 0, 20, 17, 0, 3.71, 4.7 * (1 - p) ** 1.5);
      arc(c, flame, x - 8, 0, 18, 11, .2, 3.22, 2.9 * (1 - p) ** 1.5);
    });
  }
  cut(c, gold, -.04, 63, 5.1 * (1 - p) ** 2, -2);
}

function chime(c, p, color, angle) {
  const t = open(p), w = 1 - p;
  at(c, 0, 0, angle - t * .8, () => {
    for (let i = 0; i < 2; i++) {
      const r = 23 - i * 9 + 18 * t;
      arc(c, color, 0, 0, r * .68, r, 1 + i * PI, 5.7, (i ? 3.5 : 5.4) * w ** 1.4);
      dot(c, r * .68 * cos(1 + i * PI), r * sin(1 + i * PI), 3.4 * w, "#fff5bb");
    }
    cut(c, color, 1.28, 43 + 21 * t, 5 * w ** 3, 0);
  });
}

function peaks(c, p) {
  const t = open(p);
  for (const i of [-1, 1, 0]) {
    const h = (i ? 25 : 41) * (1 - .46 * t);
    at(c, i * (20 + 9 * t), 8 - h + i * 3 - 11 * t, -.12 * i + t * .16, () => {
      for (const s of [-1, 1]) {
        c.beginPath();
        c.moveTo(0, 0);
        c.lineTo(s * h * .55, h);
        c.lineTo(4, h * .78);
        c.lineTo(-1, h * .43);
        c.fillStyle = gradient(c, 0, 0, 0, h, s > 0
          ? ["#f5e3c3", "#886548", "#4e2b1000"] : ["#c8dcff", "#202336", "#25151400"]);
        c.fill();
        stroke(c, steel, u => [s * h * .23 * u, u * h * .4], 1.75 * (1 - p));
      }
    });
  }
  cut(c, pearl, -.23, 82, 5.4 * (1 - p) ** 2, 5);
}

function dipper(c, p) {
  const t = open(p);
  at(c, 0, 0, -.7 + t * .5, () => {
    const stars = [[-35, 7], [-22, -2], [-8, -2], [5, -13], [21, -11], [29, 7], [14, 13]];
    for (const [i, [x, y]] of stars.entries()) {
      const [x2, y2] = stars[i === 6 ? 3 : i + 1];
      const d = .81 + .45 * t;
      cut(c, gold, Math.atan2(y2 - y, x2 - x), d * Math.hypot(x2 - x, y2 - y) + 3,
        2 * (1 - p), 0, (x + x2) * .5 * d, (y + y2) * .5 * d);
      dot(c, x * d, y * d, 3.85 - 2 * t, "#ffdc79");
      dot(c, x * d, y * d, 2.3 - t, "#fffde9");
    }
    cut(c, gold, -.48, 81, 6 * (1 - p) ** 2.6, 1);
  });
}

const paintings = {
  221: (c, p) => pressure(c, p, gold),
  226: meridian,
  241: palm,
  245: (c, p) => chime(c, p, gold, -.23),
  249: (c, p) => thread(c, p, ruby, .82),
  253: (c, p) => sabre(c, p, scarlet, steel, -1.29, 14),
  257: (c, p) => thrust(c, p, scarlet, 2),
  261: hook,
  273: (c, p) => combustion(c, p, -.27, 5),
  277: (c, p) => frost(c, p, 7),
  285: eclipse,
  289: scales,
  293: (c, p) => foliage(c, p, pine, -.78),
  301: (c, p) => smoke(c, p, jade, -.6),
  309: (c, p) => sabre(c, p, ink, scarlet, -.89, 20),
  313: (c, p) => rake(c, p, steel, false, .23),
  317: dipper,
  354: blossom,
  358: (c, p) => sabre(c, p, steel, ice, -1.04, 12),
  382: (c, p) => foliage(c, p, pine, .94),
  386: (c, p) => sabre(c, p, ice, steel, -1.67, 24),
  445: shears,
  453: serpent,
  461: (c, p) => thread(c, p, scarlet, -.29),
  465: (c, p) => rake(c, p, gold, true, .12),
  469: (c, p) => twins(c, p, scarlet, pearl, -.56),
  473: (c, p) => tide(c, p, false),
  541: gust,
  545: (c, p) => bramble(c, p, false),
  549: (c, p) => pinions(c, p, gold, jade, .72),
  553: eddy,
  565: (c, p) => chime(c, p, pearl, .72),
  569: (c, p) => combustion(c, p, -1.57, 3),
  573: (c, p) => thrust(c, p, pine, 13),
  581: (c, p) => thread(c, p, gold, -1.2),
  597: (c, p) => bramble(c, p, true),
  605: (c, p) => rake(c, p, ice, false, .12),
  609: (c, p) => tide(c, p, true),
  621: (c, p) => smoke(c, p, gold, .29),
  625: peaks,
  629: (c, p) => smoke(c, p, mist, -.12),
  633: (c, p) => sabre(c, p, steel, scarlet, -.83, 4),
  637: (c, p) => frost(c, p, 3),
  641: (c, p) => twins(c, p, ink, scarlet, -1.28),
  645: (c, p) => twins(c, p, silk, ice, .15),
  649: (c, p) => pinions(c, p, jade, pine, -1.24),
  653: (c, p) => combustion(c, p, .93, 4),
  665: (c, p) => sabre(c, p, scarlet, ink, -2.12, 23),
};

async function render(directory, manifest, catalogue) {
  for (const [id, [width, height, x, y, count, texture]] of Object.entries(manifest)) {
    const tip = texture ? await loadImage(join(directory, texture)) : null;
    const draw = catalogue[id];
    if (!draw) throw Error("Missing impact artwork for " + id);
    for (let i = 0; i < count; i++) {
      const canvas = createCanvas(4 * width, 4 * height);
      const c = canvas.getContext("2d");
      c.translate(4 * x, 4 * y);
      c.scale(width / 25, height / 25);
      const p = i / count;
      draw(c, p, tip);
      // Fade the finished painting once so overlapping strokes release together.
      const frame = createCanvas(2 * width, 2 * height);
      const output = frame.getContext("2d");
      output.globalAlpha = 1 - p * p;
      output.drawImage(canvas, 0, 0, frame.width, frame.height);
      writeFileSync(join(directory, id + "-" + i + ".png"), frame.toBuffer("image/png"));
    }
  }
}

render(process.argv[2], JSON.parse(process.argv[3]), process.argv[4] === "melee" ? require("./paint_melee_impacts.cjs") : paintings);
