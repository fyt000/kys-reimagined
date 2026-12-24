// Original transparent 4x4 base sheets and the directional bamboo tip.
// node tools/art/paint_yue_sword.cjs tmp/yue, then pack-vfx for both EFTs.
const { createCanvas } = require("@napi-rs/canvas");
const { mkdirSync, writeFileSync } = require("node:fs");
const { join } = require("node:path");
const { brush, glow, leaf } = require("./paint_brushes.cjs");
const { sin, cos, PI } = Math;
const jade = ["#075347", "#54d9a8", "#fffde3"];
const ivory = ["#27b080", "#bdffc7", "#fffde3"];

function paintKey(c, phase, key, ultimate) {
  const t = key / 3;
  if (phase === 0) {
    const radius = (ultimate ? 39 : 20) * (1 - .79 * t);
    for (let i = 0; i < (ultimate ? 6 : 3); i++) {
      const a = i * 2.4 + t * 1.7;
      leaf(c, radius * cos(a), .54 * radius * sin(a) + 18 - t * 30,
        a + 1.6, 13 + 5 * sin(a), 2.9, i % 2 ? jade : ivory);
    }
    glow(c, 0, 6 - 18 * t, 10 + 17 * t, 3 + 5 * t, "#99ef99");
    leaf(c, -16, 7 - 18 * t, -.21, 20 + 24 * t, 1 + t, ivory);
  } else if (phase === 1) {
    // Equipment can convert either skill into a projectile.
    c.translate(79, 0);
    const phase = key * PI / 2;
    for (let i = 0; i < 4; i++) {
      brush(c, -166 + i * 19, 172 - i * 19, ["#39d59579", "#075347", "#77ffcb", "#fffde3"][i],
        u => (1 - u) * (2 + i * 3) * sin(phase + u * PI + i),
        u => [12, 6, 4, 1.7][i] * sin(PI * u));
    }
    glow(c, -5, 0, 22, 12, "#9debaa");
    leaf(c, -53, 3, -.05, 61, 5, ivory);
    leaf(c, -47, 2, -.36, 31, 3, jade);
  } else {
    const impact = phase === 2;
    const count = impact ? 6 : 4;
    for (let i = 0; i < count; ++i) {
      const a = 2 * PI * i / count + .35;
      const r = t * (impact ? 39 : 26);
      leaf(c, r * cos(a), r * sin(a), a + t * 1.7, 20 - 10 * t,
        2.8 - 1.5 * t, i % 2 ? ivory : jade);
    }
    if (impact) {
      glow(c, 0, 0, 32 - 25 * t, 22 - 15 * t, "#ffcb6d");
      c.rotate(-.55);
      for (let i = 0; i < 4; i++) {
        c.rotate(PI / 2);
        brush(c, -1, (1 - t * .89) * (i % 2 ? 49 : 21), "#fffade", () => 0, u => 4 * (1 - u));
      }
    }
  }
}

function sheets(dir) {
  mkdirSync(dir, { recursive: true });
  for (const id of [669, 673]) {
    const sheet = createCanvas(2048, 2048);
    const c = sheet.getContext("2d");
    for (let row = 0; row < 4; ++row) {
      const [w, h] = [[112, 112], [208, 104], [152, 152], [112, 112]][row];
      for (let key = 0; key < 4; ++key) {
        c.save();
        c.translate(512 * key + 256, 512 * row + 256);
        c.scale(512 / w, 512 / h);
        paintKey(c, row, key, id === 673);
        c.restore();
      }
    }
    writeFileSync(join(dir, "eft" + id + ".png"), sheet.toBuffer("image/png"));
  }
}

function strikes(dir) {
  for (const [phase, count] of [["pose", 32], ["strike", 10]]) {
    for (let i = 0; i < count; ++i) {
      const pose = phase === "pose";
      const image = pose ? createCanvas(320, 320) : createCanvas(448, 336);
      const c = image.getContext("2d");
      c.scale(4, 4);
      c.translate(pose ? 40 : 78, pose ? 40 : 42);
      if (pose) {
        c.scale(1, .5);
        c.rotate(i * PI / 16);
        leaf(c, -35, 3, -.15, 58, 4.1, ivory);
        leaf(c, -12, 2, .46, 22, 3.3, jade);
        leaf(c, -4, 0, -.69, 17, 2.4, jade);
      } else {
        const t = i / count;
        for (let j = 0; j < 3; j++) {
          brush(c, -72 + 51 * t, 88 - 48 * t, ["#075347", "#70f9c1", "#fffde3"][j],
            u => (1 - u) * (22 - 42 * t) + sin(PI * u) * (7 - j * 2),
            u => (4.8 - 1.83 * j) * sin(PI * u) * (1 - t));
        }
        leaf(c, -28 + t * 20, 2 - 24 * t, -.3 - t, 17, 2.7, ivory);
      }
      writeFileSync(join(dir, "669-" + phase + "-" + i + ".png"), image.toBuffer("image/png"));
    }
  }
}

module.exports = { strikes };
if (require.main === module) sheets(process.argv[2]);
