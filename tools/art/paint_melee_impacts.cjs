// A melee hit shares its origin with the hand or weapon. +X points into
// the strike. The renderer rotates the finished layers together in battle.
const { brush, dot, glow, leaf, shard } = require("./paint_brushes.cjs");
const {
  clamp, open, at, gradient, stroke, cut, arc, petal,
  jade, gold, pearl, steel, scarlet, ruby, ice, mist, surf,
} = require("./impact_brushes.cjs");
const { PI, sin, cos, abs } = Math;

// Retain the original brush texture on the knuckles. A narrow ink backing
// at the base of the tips holds the silhouette over a moving gold fist.
// Split the ends away with an opening mask as the bright knot contracts.
function ironFist(c, p, ivory) {
  const lift = open((p - .24) / .76);
  const punch = sin(PI * clamp(p / .34));
  const radius = 48 + punch + lift;
  const inkTips = [
    [-.48, 46, 2.5], [.56, 43, -3], [1.34, 39, -4], [2.25, 46, 3],
    [2.81, 43, 3], [3.64, 45, -4], [4.3, 47, 6], [5.24, 46, -2],
  ];
  c.save();
  if (lift > 0) {
    c.beginPath();
    c.rect(-50, -50, 100, 100);
    // Separate the ink at uneven depths, leaving tapered flecks on release.
    for (let i = 0; i <= 128; ++i) {
      const a = i * PI / 64;
      const r = (40 + 4 * sin(7 * a) + 3 * sin(15 * a)) * lift;
      if (i === 0) c.moveTo(r, 0);
      else c.lineTo(r * cos(a), r * sin(a));
    }
    c.closePath();
    c.clip("evenodd");
  }
  for (const [angle, length, curl] of inkTips) {
    at(c, 0, 0, angle, () => {
      const w = 6 - 2.4 * lift;
      const paint = gradient(c, 13, 0, length, 0, ["#27141500", "#210f18", "#0b0a16", "#18101a84"]);
      brush(c, 10, length - 10 + 2 * punch, paint, u => curl * sin(PI * u),
        u => w * sin(PI * u) ** .84 * (1.23 - .7 * u + .13 * sin(29 * u)));
    });
  }
  c.drawImage(ivory, -radius, -radius, radius * 2, radius * 2);
  c.restore();
  const knot = 1 - clamp((p - .18) / .32);
  if (knot > 0) {
    const r = 25 * knot + 2 * punch;
    glow(c, 0, 0, r * 1.3, r, "#ffefd0");
    const chalk = c.createRadialGradient(0, 0, r * .29, 0, 0, r * .84);
    chalk.addColorStop(0, "#ffffff");
    chalk.addColorStop(.47, "#fffff4da");
    chalk.addColorStop(1, "#fff8da00");
    dot(c, 0, 0, r, chalk);
    for (const [angle, length] of inkTips) {
      at(c, 0, 0, angle, () => {
        const tip = r * length / 39;
        brush(c, -1, tip, gradient(c, 0, 0, tip, 0, ["#ffffff", "#fffffb", "#fff5d900"]),
          u => -u * u * 2 * knot, u => 6 * knot * (1 - u) ** .94);
      });
    }
  }
}

// The palm flattens a sheet of air at contact. The back of the sheet
// clears as its ivory lip rolls away from the fingers.
function vajraPalm(c, p) {
  const t = open(p);
  const height = 29 + 18 * open(p * 1.35);
  const depth = 9 + 33 * t;
  const width = (1 - p) ** .78;
  const pressure = 1 - clamp(p * 3.2);
  at(c, 0, 0, -PI / 2, () => {
    // x runs across the palm. The arc is flatter in the middle and the
    // two curling ends fall behind the leading edge at different rates.
    const wave = u => depth - (9 + 14 * t) * u ** 2 - 11 * u ** 4 + 2 * u;
    function lip(back, front, colors) {
      c.beginPath();
      for (const side of [back, front]) {
        for (let i = 0; i <= 64; ++i) {
          const u = (i / 32 - 1) * (side === back ? 1 : -1);
          const swell = width * (1 - abs(u) ** 3) ** .76;
          const grain = side < 0 ? .046 * sin(u * 14) + .024 * sin(u * 41) : 0;
          c.lineTo(height * u, wave(u) + side * swell * (1 + grain));
        }
      }
      c.closePath();
      c.fillStyle = gradient(c, -height, 0, height, 0, colors);
      c.fill();
    }
    lip(-26, 1, ["#ff9c1400", "#ffbf3035", "#fff19849", "#ffa61238", "#e9891000"]);
    lip(-18, 3, ["#dd680300", "#ffa01b50", "#fff8d177", "#ffcc4e61", "#c65a1100"]);
    lip(-12, 6, ["#84340011", "#ba570887", "#ffdb7c99", "#d06209a5", "#75250817"]);
    lip(-3, 6, ["#7e300917", "#743515ee", "#7a3817", "#8f3810fa", "#76221222"]);
    lip(-7, 3, ["#ffb11e44", "#ffc134", "#fffde3", "#ffcf4a", "#ff9f1937"]);
    lip(-3, 2.4, ["#fffb9c93", "#fffde3", "#ffffff", "#ffffe3", "#ffe493a3"]);
    for (const s of [-1, 1]) {
      const start = .38 + s * .16;
      const turn = start + .43;
      stroke(c, gold, u => {
        const x = s * (start + u * (turn - start));
        return [height * x, wave(x) + (4 - u * 19) * width];
      }, 2.3 * width);
    }
    if (pressure > 0) {
      const h = 27 * pressure;
      glow(c, 0, 1, 30 * pressure, 17 * pressure, "#ffda6a");
      brush(c, -h, 2 * h, gradient(c, -h, 0, h, 0,
        ["#fff4a500", "#fff5bd", "#ffffff", "#fff3bd", "#fff6ba00"]),
        u => -7 + 10 * sin(PI * u), u => 9 * pressure * sin(PI * u) ** 1.6);
    }
  });
}

// Continue the painted blue talons across the contact. The longest cut
// opens first. The three edges part as the roots disappear into the hand.
function whiteBone(c, p) {
  const spread = open(p);
  const close = clamp((p - .24) / .76);
  for (const n of [-1, 1, 0]) {
    const sweep = open(p * 2.2 - .12 * abs(n));
    const start = -15 - 2 * n + 46 * close;
    const length = 43 - 8 * abs(n) + 21 * sweep - 47 * close;
    const width = (n ? 3.1 : 4.2) * (1 - .68 * close);
    const center = u => n * (9 + 9 * spread + 3 * u) + (u ** 2 * 26 - u * 9)
      * (.55 + .45 * sweep) + 6 * close - 1;
    function incision(offset, weight, colors) {
      const paint = gradient(c, start, 0, start + length, 0, colors);
      brush(c, start, length, paint, u => center(u) + offset * width * sin(PI * u),
        u => weight * width * sin(PI * u) ** .82 * (1.17 - .4 * u + .05 * sin(u * 33 + n)));
    }
    incision(.09, 1.59, ["#002eb400", "#003bd07d", "#053cbf8e", "#1da6e800"]);
    incision(.15, 1.24, ["#01103600", "#03123b", "#051646", "#054da488"]);
    incision(-.26, 1.06, ["#0757d700", "#0875c2df", "#3edcff", "#119dff70"]);
    incision(-.32, .57, ["#74dfff00", "#83ceffe0", "#ffffff", "#8df4ff88"]);
    incision(-.59, .29, ["#74dfff00", "#d3f9ffdd", "#ffffff", "#ffffff00"]);
    incision(.49, .22, ["#011c5600", "#043383", "#0b2a63", "#01296500"]);
  }
}

// Weapons leave a crease along a particular path. Keep the underside dark
// enough to read against both pale stone and the white of the painted steel.
function cleave(c, colors, length, breadth, bow) {
  const [shadow, body, glint, edge] = colors;
  const y = u => bow * (2 * u - 1) ** 2;
  function bevel(offset, w, ramp, grain) {
    brush(c, -length / 2, length, gradient(c, -length / 2, 0, length / 2, 0, ramp),
      u => y(u) + offset * breadth * sin(PI * u),
      u => breadth * sin(PI * u) ** .69 * (w + grain * (sin(u * 36) + .6 * sin(u * 71))));
  }
  bevel(.05, 1.20, [shadow + "00", shadow + "ee", shadow, body + "90"], .10);
  bevel(.25, .86, [body + "23", body, glint, shadow + "64"], .05);
  bevel(.22, .50, [glint + "35", edge, edge, glint + "be"], .025);
  bevel(-.45, .10, [body + "00", glint, body, shadow + "00"], .05);
}

// A flexible whip leaves one long hairline and a short, heavy return
// from its gilt barb. Both strokes snap back along the same diagonal.
function dragonWhip(c, p) {
  const t = open(p), w = 1 - p;
  at(c, 4 * t, -2 * t, -1.02 + .26 * t, () => {
    cleave(c, jade, 88 - 10 * t, 5.2 * w ** 1.3, -5 - 13 * t);
    stroke(c, gold, u => [12 - 22 * u + 18 * u ** 3 + 8 * t, -22 + 44 * u - 6 * t],
      5.4 * w ** 1.5, -.42);
    stroke(c, jade, u => [-21 + 40 * u - 7 * t, 19 * (1 - u) ** 2 + 4 + t * 7],
      3 * w, -.48);
    at(c, -16 - 17 * t, 9 + 5 * t, -1.25 - .6 * t, () => {
      shard(c, 0, 0, 13 * w, 3 * w, 0, [gold[0], gold[2], gold[3], gold[1]]);
    });
  });
}

// The outer talons rake inward, then hook down at their tips.
function eagleGrip(c, p) {
  const t = open(p), w = 1 - p;
  at(c, 2 * t, 0, -.52 + .25 * t, () => {
    for (const i of [-1, 1, 0]) {
      const start = -35 + 6 * abs(i) + 28 * t;
      const end = 39 - 9 * abs(i) - 4 * i;
      const y = u => i * (18 - 7 * t * u) + 2 + 9 * (1 - 2 * u) ** 2
        - 3 * sin(PI * u) + (10 + 4 * t) * u ** 7;
      stroke(c, gold, u => [start + (end - start) * u, y(u)],
        (i ? 4.8 : 6.3) * w ** 1.16, .18);
    }
  });
}

// The original brush writes a hooked stroke. Parallel, broken bristles
// trail a narrow gold edge, then lift away into two drops of ink.
function calligraphy(c, p) {
  const t = open(p), w = 1 - p;
  at(c, 0, 0, .78 - .18 * t, () => {
    const begin = 32 * t - 41, length = 81 - 31 * t;
    const path = u => 1 + 5 * sin(PI * (u - .49)) - 25 * u ** 6 - 9 * t;
    const bristle = (offset, width, paint) => {
      brush(c, begin, length, paint, u => path(u) + offset * w * sin(u * PI),
        u => width * w * sin(PI * u) ** .58 * (1.1 - .36 * u + .10 * sin(38 * u) + .04 * cos(73 * u)));
    };
    bristle(0, 12, gradient(c, begin, 0, 35, 0, ["#27121b87", "#0c0b12", "#120f13", "#211915df"]));
    bristle(-10, 2.1, "#13090cbe");
    bristle(11, 1.5, "#210f12dc");
    bristle(3, 5, gradient(c, -35, 0, 38, 0, ["#b7832d00", "#ffbb2c", "#ffdd78", "#be751500"]));
    bristle(4.5, 2.4, "#fffbdc");
    for (const [x, y, size] of [[-24, -19, 5.2], [-6, 20, 3.8]]) {
      at(c, x - 8 * t, y * (1 + .59 * t), x / 19, () => {
        c.scale(.77, 1.42);
        dot(c, 0, 0, size * w, "#161117");
        dot(c, 0, -size * .37, size * .37 * w, "#986421");
      });
    }
  });
}

// A single deep incision opens along the heavy sword's edge. The bright
// bevel peels back, exposing a charcoal seam and two flakes of dark iron.
function heavySword(c, p) {
  const t = open(p), w = 1 - p;
  at(c, 3 * t, 0, -.85 + .12 * t, () => {
    cleave(c, ["#080a14", "#1e427a", "#7ab9ff", "#ffffff"], 106, 10.4 * w ** 1.22, 4.5);
    cut(c, steel, -.16, 70 - 22 * t, 4.2 * w, -1.4, -3, 6 + 12 * t);
    for (const side of [-1, 1]) {
      at(c, -7 * side, 7 * side, side > 0 ? .84 : -1.87, () => {
        const d = 3 + 21 * t;
        shard(c, d, 0, (side > 0 ? 29 : 25) * w, 5.4 * w, 4 * w,
          [steel[0], "#222533", "#e8f1ff", steel[1]]);
      });
    }
  });
}

// The painted gold and blue blades break at the crossing. The shorter
// gold cut opens first, leaving the long blue edge to follow through.
function heavenAndDragon(c, p) {
  const t = open(p), w = 1 - p;
  for (const side of [1, -1]) {
    const color = side > 0 ? gold : steel;
    const gap = 21 * open((p - (side > 0 ? .1 : .2)) / .87);
    at(c, 0, 0, side * (.67 + .12 * t), () => {
      for (let half = 0; half < 2; half++) {
        c.rotate(PI);
        const length = (side > 0 ? 43 : 49) - gap * .75;
        stroke(c, color, u => [gap - 5 + length * u, -2 * u ** 2],
          (side > 0 ? 6 : 6.7) * w ** (side > 0 ? 1.45 : 1.15), -.62);
      }
    });
  }
}

// A brief impression of the artist's wet brush connects the new motion to
// the texture of the existing strike. It lifts before the outer pieces part.
function impression(c, paint, x, y, rx, ry, alpha) {
  if (alpha <= 0) return;
  c.save();
  c.globalAlpha *= alpha;
  c.drawImage(paint, x - rx, y - ry, 2 * rx, 2 * ry);
  c.restore();
}

// Keep the plum-colored underside of the poison against the yellow palm.
// Larger drops cling to the leading edge before pulling free.
function fivePoisons(c, p, venom) {
  const t = open(p), w = 1 - p;
  const sap = ["#250e31", "#51610a", "#bbeb24", "#fcffb7"];
  impression(c, venom, 0, 0, 32 + 13 * t, 34 + 10 * t, .94 - p * 2.6);
  at(c, 6 + 17 * t, -4 * t, -.22, () => {
    stroke(c, sap, u => [-23 + 24 * sin(u * PI) + u * 4, 67 * (u - .5)],
      8.2 * w ** 1.24, .1);
    stroke(c, sap, u => [-4 + 21 * u, 1 - u ** 2 * 24],
      4.5 * w, -.56);
  });
  for (const [a, d, size] of [[-1.42, 24, 5], [-.57, 23, 6], [.63, 17, 4.8]]) {
    at(c, 0, 0, a + .28 * p, () => {
      const r = size * (1 - .61 * p);
      c.translate(d + (42 - d) * t, 6 * p * p);
      c.scale(1.2, .87);
      dot(c, 0, 0, r, sap[0]);
      dot(c, -.2, -.3, r * .87, gradient(c, 0, -r, 0, r, [sap[3], sap[2], sap[1]]));
      dot(c, r * .3, -r * .38, r * .26, "#ffffd8");
    });
  }
}

// The palm drives a fan of plate ice forward. Thin planes separate along
// dark faults. One face catches white light while the other stays clear.
function icePalm(c, p) {
  const t = open(p), w = 1 - p;
  const plates = [[-1.52, 29, 5.4], [-.85, 41, 8.5], [-.15, 45, 8], [.61, 39, 7.2], [1.43, 32, 5]];
  for (const [a, length, width] of plates) {
    at(c, 0, 0, a * (.84 + .34 * t), () => {
      const base = -6 + 35 * open((p - .13) / .88);
      const h = width * w ** .79;
      const tip = length + 5 * t - base;
      const facet = gradient(c, base, -h, base + tip, 0, ["#1c48a480", "#46c9ffb9", "#e1fcff"]);
      shard(c, base, 0, tip, h, -4 * w,
        [ice[0], facet, "#f0ffff", "#1386dde0"]);
      cut(c, ice, -.10, tip * .84, h * .29, .94, base + tip * .52, -h * .15);
    });
  }
  at(c, -1, 0, 1.41 - t * .3, () => {
    cleave(c, ice, 67 - 17 * t, 6.8 * w ** 1.62, 13 + t * 11);
  });
}

// The six points already circling the hand unfurl into six tongues of
// flame. Opening their roots leaves a clear window back onto the palm.
function sixSuns(c, p) {
  const t = open(p), w = 1 - p;
  const sun = ["#6e210a", "#e86b05", "#ffca39", "#fffdd6"];
  const gap = open((p - .08) / .92);
  for (let i = 0; i < 6; ++i) {
    const length = (i % 2 ? 34 : 41) + 4 * t;
    at(c, 0, 0, i * PI / 3 - .35 + .96 * t, () => {
      stroke(c, sun, u => {
        const r = -5 + gap * 32 + (length + 5 - gap * 32) * u;
        const a = u * u * .69 + .28 * sin(PI * u) - .08 * sin(2 * PI * u);
        return [r * cos(a), r * sin(a)];
      }, (i % 2 ? 6.6 : 7.4) * w ** .95, -.07);
    });
  }
  const heat = 1 - clamp(p * 3.6);
  if (heat > 0) {
    glow(c, 0, 0, 25 * heat, 23 * heat, "#fffbb9");
  }
}

// The fingertips pluck a sprig across the target. Hold one tiny flower
// at its tip as the two loose petals drift away on different paths.
function plumHand(c, p) {
  const t = open(p), w = 1 - p;
  at(c, 1 + 6 * t, 0, -.86 - .39 * t, () => {
    stroke(c, ["#281326", "#74203e", "#ff6387", "#fff0cc"],
      u => [-42 + 72 * u, -8 + sin(PI * u) * (8 + 4 * t) - 2 * u], 4.9 * w, -.6);
    stroke(c, ruby, u => [-7 + 35 * u, -1 + 23 * u - 7 * u * u], 3.9 * w, -.4);
    const x = 18 + 6 * t, y = -4 - 6 * t;
    for (let i = 0; i < 5; ++i) {
      petal(c, x, y, .44 * t + i * 2 * PI / 5, .81 * (1 - .6 * p), .98);
    }
    dot(c, x, y, 3.3 * w, "#ffdf94");
    petal(c, -2 + 16 * t, 4 + 22 * t, 1.35 - 2.36 * t, .87 * w, .72 + .24 * sin(t * PI));
    petal(c, -16 - 14 * t, -5 - 23 * t, -.78 - 2.21 * t, .65 * w, .95 - .64 * t);
  });
}

// Long, low folds of lavender hang behind the wrist, then drop away.
// The second fold falls more slowly and the tips separate in the air.
function sorrowPalm(c, p) {
  const t = open(p), w = 1 - p;
  const violet = ["#261439", "#653192", "#d6a8fc", "#fff1ff"];
  at(c, 0, 4 * t, .29, () => {
    for (const i of [-1, 1, 0]) {
      const start = -38 + 21 * t + 4 * abs(i);
      const end = 38 - i;
      const curve = u => i * (11 + 8 * t) + t * (3 + i)
        + (11 - 3 * i) * sin(PI * (2 * u - .8 + .39 * t)) - 4 * u;
      const wash = gradient(c, start, 0, end, 0, ["#3b074300", "#54248c9c", "#cc70ff79", "#d7a2ff00"]);
      brush(c, start, end - start, wash, u => curve(u) + 4, u => (i ? 9 : 13) * w * sin(PI * u));
      stroke(c, i ? mist : violet, u => [start + (end - start) * u, curve(u)],
        (i ? 3.9 : 7.2) * w ** (i ? 1.3 : .92), .24);
    }
  });
}

// Seven irregular splits burn through the painted heart of the fist.
// The ember edge recedes to expose the blackened cracks underneath.
function sevenWounds(c, p, fire) {
  const t = open(p), w = 1 - p;
  impression(c, fire, 0, 0, 35 + 10 * t, 33 + 7 * t, .98 - p * 2.4);
  const cracks = [[-.33, 45, 1], [.58, 36, -1], [1.42, 42, 1], [2.45, 33, 1],
    [3.17, 42, -1], [4.05, 32, 1], [4.76, 46, -1]];
  for (const [a, length, s] of cracks) {
    at(c, 0, 0, a, () => {
      const start = -3 + 29 * open((p - .16) / .82);
      const span = length + 2 * t - start;
      const line = u => s * 5.5 * (1 - abs(u * 2 - 1) - .76 * u + .12 * sin(16 * u + a));
      const breadth = u => w * (1 - u) ** .68 * (1.09 + .16 * sin(27 * u));
      const soot = gradient(c, start, 0, start + span, 0, ["#37081a00", "#4a0920e7", "#270717ee", "#340d1760"]);
      brush(c, start, span, soot, line, u => breadth(u) * 6.2);
      const coal = gradient(c, start, 0, start + span, 0, ["#fffbd700", "#ffc13e", "#ee360b", "#7c0b15"]);
      brush(c, start, span, coal, u => line(u) + w * .92, u => breadth(u) * (4.2 - 2.6 * t));
    });
  }
}

// A short, forged edge buckles at the middle. Two copper burrs lift from
// opposite corners, leaving a narrow orange seam along the palm.
function ironPalm(c, p) {
  const t = open(p), w = 1 - p;
  const copper = ["#30131a", "#a43713", "#ffa435", "#fff7bb"];
  at(c, 4 + 26 * t, 0, -1.62, () => {
    const span = 37 + 6 * t;
    const bend = u => -13 * abs(2 * u - 1) ** 3;
    function fold(r, offset, colors) {
      const dye = gradient(c, -span, 0, span, 0, colors);
      brush(c, -span, 2 * span, dye, u => bend(u) + offset * w,
        u => r * w ** 1.2 * (1 - abs(2 * u - 1) ** 4));
    }
    fold(13, -5, ["#310e0e00", "#963a16ad", "#e07017ac", "#600f0e00"]);
    fold(8, 0, ["#230d1100", "#441724", "#4d1512", "#330f18", "#63190c00"]);
    fold(5, -1, ["#cd3f0400", "#e75b0d", "#ffe076", "#ff7e11", "#fd8b1000"]);
    fold(2.5, .8, ["#ec961600", "#ffc463", "#ffffff", "#ffe295", "#ff952000"]);
    cut(c, copper, .04, 45 * w, 3.9 * w, .7, 3, -8 - 16 * t);
    for (const side of [-1, 1]) {
      at(c, side * (15 + 16 * t), 6 + 13 * t, 1.47 - side * (.75 + .73 * t), () => {
        shard(c, 0, 0, 19 * w, 3.8 * w, 2, [copper[0], copper[1], copper[3], copper[2]]);
      });
    }
  });
}

// The ridges echo the peaks painted on the hand. Step the planes out in
// sequence. One steep central ridge carries most of the weight.
function mountMeru(c, p) {
  const t = open(p), w = 1 - p;
  // Across the palm, a single jagged fold splits into gold and umber faces.
  at(c, 2 + 15 * t, 0, -1.72, () => {
    for (const [x, peak, span, h] of [[-20, 5, 14, 31], [23, 11, 14, 39], [-3, 27, 21, 56]]) {
      const depth = h * w;
      const width = span * (1 - .55 * p);
      at(c, x * (1 + .14 * t), peak, 0, () => {
        const ramp = gradient(c, 0, -depth, 0, 0, ["#4e1c0c00", "#8a420fbf", "#ffc538ed", "#fffbb9"]);
        const shade = gradient(c, 0, -depth, 0, 0, ["#46131a00", "#421521d4", "#b35d12"]);
        for (const side of [-1, 1]) {
          const ridge = u => [side * width * (u + .08 * sin(8 * u)) - 4 * w * u, -depth * u];
          c.beginPath();
          c.moveTo(0, 0);
          for (let i = 1; i <= 18; ++i) c.lineTo(...ridge(i / 18));
          c.lineTo(-6 * w, -depth);
          c.lineTo(-3 * w, -depth * .6);
          c.lineTo(-4 * w, -depth * .42);
          c.fillStyle = side > 0 ? shade : ramp;
          c.fill();
        }
        stroke(c, gold, u => [-width * (u + .08 * sin(8 * u)) - 4 * w * u, -depth * u],
          3.4 * w, -.44);
        stroke(c, pearl, u => [-u * 5 * w + 1.4 * sin(PI * 2 * u), -depth * u * .88],
          2.1 * w, -.63);
      });
    }
  });
}

// The two teeth close across the bite as the powdery snow lifts. Keep the
// pale tips smooth so they remain separate from the textured serpent.
function snowSerpent(c, p, spray) {
  const t = open(p), w = 1 - p;
  impression(c, spray, -3, 0, 30 + 10 * t, 36 + 8 * t, .76 - 1.81 * p);
  const frost = ["#003144", "#087b87", "#8ceadf", "#ffffff"];
  for (const s of [-1, 1]) {
    at(c, 0, 0, -.28, () => {
      const gap = s * (17 - 18 * open(p * 3));
      const x = -6 + 16 * t;
      stroke(c, frost, u => [x + 35 * u - 23 * u * u, gap + s * (21 - 40 * u)],
        6.5 * w ** 1.34, -.69);
      stroke(c, surf, u => [-37 + 40 * u, s * (8 + 15 * u * u + 11 * t)],
        3.4 * w, .32);
    });
  }
}

// Bloom on the knuckles, then let the actual petals tumble away as the
// painted middle opens. Turning a petal edge-on narrows its silhouette.
function hundredFlowers(c, p, petals) {
  const t = open(p), w = 1 - p;
  const spread = open((p - .11) / .89);
  for (let i = 0; i < 5; i++) {
    const a = (i - 1.27) * 2 * PI / 5 + .53 * t;
    const r = 8 + (i % 2 ? 19 : 23) * spread;
    const angle = a + sin(i * 3.7) * spread * 1.94;
    const size = (1.06 - .49 * t + .12 * sin(i)) * (1 - p ** 3);
    petal(c, r * cos(a), r * sin(a) + 7 * p ** 2, angle, size, .24 + .74 * abs(cos(i * .15 + 3.9 * p)));
  }
  const r = 34 + 10 * t;
  impression(c, petals, 0, 0, r, r, 1 - clamp((p - .13) / .33));
}

// The jade hook turns back against a white pinion. Let the outer barbs
// separate at the tips, leaving a single long shaft in the last frames.
function craneAndSnake(c, p) {
  const t = open(p), w = 1 - p;
  const feather = ["#092736", "#436f7a", "#cef3ed", "#ffffff"];
  at(c, 0, 0, -.99 - .14 * t, () => {
    for (const side of [-1, 1]) {
      for (let i = 0; i < 3; ++i) {
        const x = 35 - i * 15 + 5 * t;
        const lift = (1 + i) * 3 * t;
        stroke(c, feather, u => [x - u * (29 - 13 * t), -2 + side
          * (u * (11 + 3 * i) + 3 * sin(PI * u) + lift)], (5.2 - .5 * i) * w, -.19);
      }
    }
    cleave(c, feather, 94 - 22 * t, 5.5 * w ** .92, 5);
    const viper = ["#032727", "#004233", "#17d17d", "#a6ffcd"];
    stroke(c, viper, u => [-26 + 46 * u + 15 * sin(PI * u) - 13 * u ** 4,
      -32 + 66 * u - 1.5 * t], 7.4 * w, .17);
    stroke(c, viper, u => [12 - 19 * u, 31 - 5 * u - 9 * u ** 2], 4 * w, -.4);
  });
}

// Everything runs inward. The dark center closes last, and the two violet
// fringes are absorbed rather than bursting out across the target.
function dissolve(c, p) {
  const t = p ** 1.36, w = 1 - p;
  const voidColor = ["#11091e", "#4c0973", "#be48ef", "#ffd5ff"];
  const size = .87 - .76 * t;
  at(c, 3 - 7 * t, 0, -.32 - 2.55 * t, () => {
    c.scale(size, size);
    const depth = c.createRadialGradient(0, 0, 1, 0, 0, 32);
    depth.addColorStop(0, "#130626");
    depth.addColorStop(.35, "#2e0b40c2");
    depth.addColorStop(.72, "#75249538");
    depth.addColorStop(1, "#8e4ae000");
    dot(c, 0, 0, 32, depth);
    for (const side of [1, -1]) {
      const twist = side > 0 ? 4.42 : 3.78;
      stroke(c, voidColor, u => {
        const a = twist * u;
        const r = (side > 0 ? 43 : 39) - 34 * u;
        return [side * r * cos(a), side * r * sin(a)];
      }, 6.9 * w ** .32, .3);
    }
    arc(c, mist, 0, 0, 12, 10, 1.45, 3.63, 2.9 * w);
  });
}

// Treat the crossing as a fold in one silk ribbon. The lit edge twists
// over its dark reverse and streams off beyond the fingertips.
function scarletPalm(c, p) {
  const t = open(p), w = 1 - p;
  at(c, 1 + 2 * t, 0, -.33 - .14 * t, () => {
    const start = -42 + 23 * t;
    const span = 83 - 21 * t;
    const wave = u => 12 * sin((2 * u - 1) * PI - .47 * t) - 2 * t;
    const width = u => w * sin(PI * u) ** .7 * (4 + 7 * abs(sin(PI * (2 * u + .21) - .7 * t)));
    const silkEdge = (a, b, ramp) => {
      brush(c, start, span, gradient(c, start, 0, start + span, 0, ramp),
        u => wave(u) + a * width(u), u => b * width(u));
    };
    stroke(c, scarlet, u => [start + span * u, -9 - 13 * sin(PI * (2 * u - 1) + .16) - 11 * t],
      3.8 * w, -.45);
    silkEdge(0, 1.15, ["#59081900", "#44081edb", "#740622", "#4b1025", "#3b0e2800"]);
    silkEdge(-.12, .89, ["#ff0b3500", "#ed1838", "#980023", "#ff3419", "#d4101d24"]);
    silkEdge(-.44, .50, ["#ff080900", "#ffcb88", "#fff1bf", "#ff523e", "#ff300800"]);
    silkEdge(-.72, .18, ["#f4443600", "#fff2bf", "#ffffff", "#ffd085", "#fb000600"]);
    silkEdge(.72, .08, ["#be2c1f00", "#ff6b4e", "#ed3453", "#fc482900"]);
  });
}

// A single jade coil unwinds from the knuckles. The ivory lip runs a
// little ahead of the ink so the curled tip reads over a green fist.
function wujiFist(c, p) {
  const t = open(p), w = 1 - p;
  const qi = ["#002933", "#007f71", "#43fdd9", "#f7fff3"];
  const gap = open((p - .09) / .91);
  at(c, 0, 0, -.75 + t * 1.84, () => {
    stroke(c, qi, u => {
      const angle = (u + gap * (1 - u) * .63) * PI * 2.41;
      const r = -7 + 47 * u + (1 - u) * gap * 34 + 4 * t;
      return [r * cos(angle), r * sin(angle)];
    }, 7.3 * w ** .87, -.2);
    arc(c, jade, 0, 0, 37 + 6 * t, 35 + 6 * t, .26 + .59 * t, 2.84 - 1.34 * t, 3.5 * w);
  });
}

function bambooTip(c, p) {
  const t = open(p), width = 1 - p;
  glow(c, 0, 0, 14 * width, 13 * width, "#ffcc68");
  for (let i = 0; i < 4; ++i) {
    at(c, 0, 0, -.43 + i * PI / 2, () => {
      const reach = i % 2 ? 14 : 31;
      brush(c, -1, reach * (1 - .48 * p), "#fff8c9", () => 0, u => 2.4 * width * (1 - u));
    });
  }
  for (let i = -1; i <= 1; ++i) {
    leaf(c, i * t * 23, -t * (16 - i * 5) + p * p * 26,
      i * .86 - .52 + 2 * t, 20 - p * 8, 2.9 * width, ["#075347", "#88fbb7", "#fffed1"]);
  }
}

module.exports = {
  224: vajraPalm,
  241: ironFist,
  261: dragonWhip,
  265: eagleGrip,
  281: fivePoisons,
  334: icePalm,
  346: sixSuns,
  441: plumHand,
  449: calligraphy,
  477: heavySword,
  501: sorrowPalm,
  509: sevenWounds,
  513: ironPalm,
  517: mountMeru,
  521: snowSerpent,
  525: hundredFlowers,
  561: heavenAndDragon,
  577: craneAndSnake,
  585: whiteBone,
  589: dissolve,
  601: scarletPalm,
  661: wujiFist,
  669: bambooTip,
  685: require("./paint_yeqiuquan.cjs").impact,
};
