// Bake looping ribbons. X follows the hop or circumference. Negative Y faces out.
const { createCanvas, Path2D } = require("@napi-rs/canvas");
const { writeFileSync } = require("node:fs");
const { join } = require("node:path");
const { sin, cos, PI, pow, abs } = Math;
const tau = 2 * PI;

const { random, dot, glow, brush, leaf } = require("./paint_brushes.cjs");
const { link, spark, impact, shenmenCast } = require("./paint_chains.cjs");

// The snout lifts and the jaw opens at release. The outer locks of the mane
// lag behind the face, then carry the last glints outward as it vanishes.
function lionCast(c, p) {
  const ramp = (a, b) => {
    const t = Math.max(0, Math.min(1, (p - a) / (b - a)));
    return t * t * (3 - 2 * t);
  };
  const roar = ramp(.08, .32), blow = ramp(.18, .6), fade = ramp(.45, .99);
  const shadow = "#2b110e", bronze = "#944015", fire = "#ef831e";
  const gold = "#ffc14b", ivory = "#fff2ae";
  function shape(path, fill, stroke, width = 1) {
    const outline = new Path2D(path);
    c.fillStyle = fill;
    c.fill(outline);
    if (stroke) {
      c.strokeStyle = stroke;
      c.lineWidth = width;
      c.stroke(outline);
    }
  }
  function mirror(fn) {
    for (const side of [-1, 1]) {
      c.save();
      c.scale(side, 1);
      fn(side);
      c.restore();
    }
  }
  c.save();
  c.lineJoin = "round";
  const zoom = .33 + .43 * ramp(-.04, .35) + .14 * roar + .12 * fade;
  c.scale(zoom, zoom);
  c.translate(0, 2 - 5 * roar);
  glow(c, 0, 0, 69, 53, "#f89821");

  // A heavy, rounded mane hangs below the jaw. The outer curls lift slightly
  // as the roar passes, with the smaller locks nested inside the silhouette.
  mirror(side => {
    c.scale(.86 + .14 * blow, .93 + .07 * roar);
    c.rotate(side * .028 * sin(8 * p));
    shape("M-1 -48 C13 -51 21 -45 28 -41 C46 -42 54 -29 52 -18 C62 -6 56 6 55 13 Q56 35 38 39 Q30 52 14 51 Q6 56 -1 56 Z",
      "#76350f", "#ef9f2a", 1.8);
    shape("M0 -42 C14 -52 36 -36 44 -25 Q25 -32 16 -19 L0 -23 Z", fire);
    shape("M0 -38 Q9 -47 28 -36 Q13 -38 8 -28 Z", gold);
    shape("M22 -31 C40 -37 55 -13 50 4 Q48 -10 31 -10 C43 -4 53 11 44 27 C46 12 30 11 24 3 Z", fire);
    shape("M26 -18 Q49 -20 50 1 Q45 -11 26 -11 M31 0 C46 5 49 18 40 28 Q44 12 29 8 Z", gold);
    shape("M26 0 C24 18 44 24 36 36 C33 24 15 30 19 46 Q5 53 0 49 L0 20 Z", fire);
    shape("M26 12 Q38 26 27 41 Q29 29 19 25 M20 29 Q23 44 8 49 Q16 41 12 30 Z", gold);
    shape("M23 -24 C26 -43 44 -42 44 -29 Q43 -20 32 -15 Z", bronze, gold, 2);
    shape("M29 -26 C31 -36 40 -35 40 -29 Q39 -24 33 -21 Z", shadow);
    for (let i=0; i<4; i++) {
      const x = 43 + i*3, y = -16 + i*5;
      c.beginPath();
      c.moveTo(x,y);
      c.bezierCurveTo(x+11,y+12,x+6+3*blow,y+25,x-6,y+36);
      c.strokeStyle = i%2 ? "#ffcb5266" : "#ffda89b0";
      c.lineWidth = 1.2;
      c.stroke();
    }
  });

  c.globalAlpha = 1 - fade * .66;
  shape("M-30 -15 L-17 -32 L0 -36 L17 -32 L30 -15 L26 8 L14 26 H-14 L-26 8 Z",
    bronze, shadow, 2);
  // The chin and lower teeth move together, independently of the upper canines.
  c.save();
  c.translate(0, 6);
  c.scale(1, .42 + .58 * roar);
  shape("M-23 0 L-19 26 L-12 36 L-9 34 L0 43 L9 34 L12 36 L19 26 L23 0 Z", bronze, gold, 2);
  shape("M-20 0 Q-17 30 -11 30 Q0 36 11 30 Q17 30 20 0 Z", "#1c0b13");
  shape("M-12 25 Q-8 17 0 21 Q8 17 12 25 Q0 33 -12 25 Z", "#b33815");
  shape("M-9 25 Q-4 19 0 23 Q4 19 9 25 Q0 24 -9 25", "#ff8240");
  mirror(() => {
    shape("M10 29 Q15 23 15 15 Q19 26 16 30 Z", ivory, shadow, 1);
    shape("M0 34 L5 32 L9 29 L8 34 L15 32 L8 39 L7 36 L0 42 Z", ivory);
  });
  c.restore();

  c.translate(0, 2 - 4 * roar);
  mirror(() => {
    // Pin the ears back and press the brow almost down to the nose.
    shape("M0 -32 Q12 -39 28 -26 Q14 -28 4 -12 L0 -17 Z", fire);
    shape("M1 -22 Q6 -36 21 -31 Q12 -29 5 -16 Z", gold);
    shape("M3 -13 L25 -25 L32 -25 L26 -15 L29 -14 L19 -5 L9 -3 Z", shadow);
    shape("M5 -11 Q13 -12 22 -19 L19 -13 Q16 -7 8 -8 Z", "#fff994");
    shape("M8 -10 L19 -16 Q15 -10 8 -10 Z", "#ffffff");
    shape("M1 -12 Q5 -22 16 -24 L13 -21 L32 -30 L25 -22 Q15 -20 5 -11 Z", ivory);
    shape("M5 -13 L2 -20 L1 -16 L0 -27 L5 -22 L10 -23 Z", bronze);
    shape("M20 -9 Q34 -21 37 -5 Q34 5 21 7 L15 -1 Z", fire);
    shape("M15 -4 Q31 -13 36 -7 Q29 -6 21 5 Z", gold);
    shape("M21 1 Q37 6 25 23 Q24 15 17 14 Z", shadow);
    shape("M22 3 Q33 5 25 18 Q24 11 19 15 Z", ivory);
    // Upper lips curl above the roots of the fangs.
    shape("M4 -6 L10 -11 L9 -5 L17 -9 L12 -3 L22 -3 L28 5 L23 13 L20 9 L14 11 L5 7 Z", gold);
    shape("M4 6 Q10 -4 18 0 L24 5 L19 5 L23 9 Q16 6 10 10 Z", ivory);
    shape("M4 8 Q11 3 22 9 L19 13 L9 12 Z", shadow);
    shape("M11 9 Q13 17 10 27 Q19 20 19 8 Z", "#fffbe0", shadow, 1.3);
    shape("M17 9 Q16 17 12 24 Q18 17 18 9 Z", "#ffbc4b");
    shape("M3 10 L6 15 L9 9 Z", ivory);
    shape("M15 2 Q26 -1 42 0 Q27 1 15 4 Z", ivory);
    shape("M18 5 Q30 5 42 12 L18 7 Z", gold);
  });
  shape("M-7 -6 L-4 -12 L0 -10 L4 -12 L7 -6 L0 -3 Z", gold);
  shape("M-12 -2 Q0 -7 12 -2 L9 4 L3 6 L0 10 L-3 6 L-9 4 Z", shadow, fire, 1.2);
  shape("M-8 -2 Q0 -5 8 -2 L3 0 L0 4 L-3 0 Z", "#96502e");
  shape("M-6 -2 Q0 -4 6 -2 L0 -1 Z", ivory);
  c.restore();
  c.globalCompositeOperation = "destination-in";
  c.globalAlpha = ramp(-.04, .21) * (1 - fade);
  c.fillStyle = "#fff";
  c.fillRect(-80, -80, 160, 160);
}

const circumference = 1024;

// The strip is periodic along its length. Paint adjacent cells past both ends
// with the same phase so moving motifs cross the seam without a cut.
function repeat(c, count, time, draw) {
  const step = circumference / count;
  for (let i = -1; i <= count; i++) {
    const j = (i + count) % count;
    c.save();
    c.translate(i * step, 0);
    draw(step, time + tau * j / count, j);
    c.restore();
  }
}

function ridge(c, color, core, w, time) {
  for (const [size, ink] of [[w * 2.2, color], [w, core]]) {
    brush(c, 0, circumference, ink, () => 0,
      u => size * (.84 + .16 * sin(tau * 7 * u + time)), 180);
  }
}

function solarWave(c, time) {
  // Nine suns follow a single travelling crest of heat. One side gathers
  // into a white-hot lens while the opposite side cools to a thin copper arc.
  repeat(c, 9, time, (step, phase) => {
    const heat = ((1 + cos(phase)) / 2) ** 4;
    const r = 3 + heat * 7;
    glow(c, 0, 0, step * .68, 13 + heat * 16, "#e84c0a");
    for (const side of [-1, 1]) {
      const bend = u => side * (4 + heat * 10) * sin(PI * u) ** 2;
      brush(c, -step * .77, step, "#f8620a", bend, u => 3.4 * sin(PI * u));
      brush(c, -step * .77, step, "#ffcf58", bend, u => 1.35 * sin(PI * u));
    }
    for (let i = 0; i < 9; i++) {
      const x = i * 7 - 36;
      const h = (3 + heat * 12) * (1 - abs(x) / 45);
      brush(c, x, 5, "#ffb230bb", u => -3 - h * u, u => 1.6 * (1 - u), 6);
    }
    dot(c, 0, 0, r + 1.6, "#ffc64a");
    dot(c, 0, 0, r, "#a6290c");
    dot(c, -r*.22, 0, r*.76, "#fff4ab");
    glow(c, -1, 0, 5 + 21*heat, 6 + 16*heat, "#ffbe39");
    dot(c, -r*.22, 0, r*.56, "#fffde1");
  });
  ridge(c, "#ff811994", "#fff5be", 1.2, time);
}

function roarWave(c, time) {
  repeat(c, 7, time, (step, phase, j) => {
    const pulse = .5 + .5 * sin(phase + j * tau / 7);
    for (let k = 0; k < 2; k++) {
      const d = 5 + 10 * k + 4 * pulse;
      brush(c, 14 * k, step * (.86 - k * .29), k ? "#f9d19280" : "#ffe4acc4",
        u => d + 4 * sin(PI * u + phase), u => (1.6 - .6 * k) * sin(PI * u));
    }
  });
  ridge(c, "#d9a253a3", "#fff4ca", 1.45, time);
}

function mirrorWave(c, time) {
  const violet = "#854fff", ice = "#33bfff";
  function glint(x, y, r, ink) {
    glow(c, x, y, 2.4*r, 1.65*r, ink);
    dot(c, x, y, .54*r, ink);
    dot(c, x, y, .31*r, "#fffaff");
    c.save();
    c.translate(x, y);
    brush(c, -1.6*r, 3.2*r, "#fcf5ff", () => 0, u => .16*r * sin(PI*u)**3);
    c.rotate(PI/2);
    brush(c, -r, 2*r, "#fcf5ff", () => 0, u => .16*r * sin(PI*u)**3);
    c.restore();
  }

  // The wave mesh maps the middle half of the band onto 28% of the strip.
  // Place the reflections in world units so they curve smoothly across that join.
  const quarter = 58 / 4;
  const strip = d => 64 * (.14 * Math.min(d, quarter) + .36 * Math.max(d - quarter, 0)) / quarter;
  function reflection(step, side, color, center, width) {
    const inner = u => strip(center(u) - width(u));
    const outer = u => strip(center(u) + width(u));
    brush(c, 0, step, color, u => side * (inner(u) + outer(u)) / 2, u => (outer(u) - inner(u)) / 2, 80);
  }
  const pulse = phase => .5 + .5*cos(2*phase - time);
  repeat(c, 6, time, (step, phase) => {
    const span = 7 + 10*pulse(phase);
    const pearl = .5 + .34*sin(phase);
    const depth = u => span * sin(PI*u) * (1 + .23*cos(tau*u + phase));
    for (const [side, ink, edge] of [[-1, violet, "#e8c2ff"], [1, ice, "#baffff"]]) {
      reflection(step, side, edge + "bd", u => 1.2*depth(u) + 2, u => 1.05*sin(PI*u));
      for (const [weight, color] of [[3.3, ink+"35"], [2.3, ink+"78"], [1.4, ink+"dc"],
                                    [.92, edge], [.48, "#fffcff"]]) {
        reflection(step, side, color, depth, u => weight * (.55 + 1.45*sin(PI*u)));
      }
      glint(pearl * step, side * strip(depth(pearl)), 3.8, ink);
    }
  });
  ridge(c, "#854fffc0", "#f3dfff", .78, time);
  repeat(c, 6, time, (step, phase) => glint(0, 0, 9 - 3*pulse(phase), violet));
}

function bambooWave(c, time) {
  // Leave dry-brush gaps behind a continuous, collision-aligned white edge.
  ridge(c, "#54d9a831", "#44d79966", 6, time);
  repeat(c, 9, time, (step, phase, j) => {
    for (let i = 0; i < 4; ++i) {
      const side = i % 2 ? -1 : 1;
      brush(c, i * 9 - 24, step * (.92 - i * .11), ["#075347", "#64e7a0", "#b4ffcd", "#f5ffdf"][i],
        u => side * (2 + i * 2.6 + 3 * sin(phase)) * sin(PI * u),
        u => (i === 0 ? 5 : 1.2) * sin(PI * u));
    }
    c.translate(5 * cos(phase), 1.6 * sin(phase));
    c.rotate(.06 * sin(phase));
    const ink = ["#075347", "#52e4aa", "#ffffda"];
    leaf(c, -22, 1, -.11, 58, 4.3, ink);
    leaf(c, -8, 1, .36 + .12 * sin(phase), 39, 4, ink);
    leaf(c, 1, -1, -.42 + .08 * cos(phase), 27, 2.8, ["#60dd95", "#ebffd9"]);
    leaf(c, step * .53, 9 + 2 * sin(phase), -.2, 9 + j, 1.3, ["#c8ffb3"]);
  });
  ridge(c, "#8ffed6", "#fffde3", 1.28, time);
}

function featherWave(c, time) {
  repeat(c, 8, time, (step, phase, j) => {
    const k = j % 2 ? -1 : 1;
    for (let i = 0; i < 4; i++) {
      brush(c, -36 + i*9, step * 1.22, ["#087774", "#5fffd6", "#d2fff1", "#6acda9"][i],
        u => k * (5 + i * 3) * sin(u * PI) * sin(4*u + time + j*PI/2),
        u => (i===0 ? 4 : 1) * sin(PI*u));
    }
    c.translate(3*sin(phase), 7*cos(phase));
    c.rotate(k*.28 + .12*sin(phase));
    leaf(c, -25, 0, 0, 54, 6, ["#29b797", "#afffea", "#ffffff"]);
    for (let i=0; i<7; i++) {
      const x = -20 + i*5;
      const shift = 5 * sin(PI*(i+1)/8);
      leaf(c, x, -shift, -.56, 11, 1.7, ["#a6fff0","#ffffff"]);
      leaf(c, x, -shift, .58, 9, 1.4, ["#5fdda7","#f5ffda"]);
    }
  });
  ridge(c, "#299e8880", "#ccfff1", .82, time);
}

function silkWave(c, time) {
  // Fold broad strands over one another. Back folds darken as the silk turns.
  for (let i=0; i<3; i++) {
    const twist = u => u*tau*4 + time + i*tau/3;
    const bend = u => 10*sin(twist(u)) + 3*sin(u*tau*7-time);
    const width = u => 1 + 6*(.5 + .5*cos(twist(u)));
    for (const [offset, weight, color] of [[0,1,"#653e9ccc"],[.2,.78,"#c894f3ce"],[.5,.35,"#ffd9faec"],[1,.1,"#fff6fc"]]) {
      brush(c,0,circumference,color,u=>bend(u)+offset*width(u),u=>weight*width(u),256);
    }
  }
  ridge(c,"#ceaaf484","#fff6ff",.78,time);
}

function waterWave(c, time) {
  repeat(c, 6, time, (step, phase) => {
    const crest = 8 + 4*cos(phase);
    for (const [h,w,col] of [[0,7,"#0f65a2"],[2,4,"#27cbed"],[4,1.5,"#dcffff"]]) {
      brush(c,-21,step*1.2,col,u=> (crest+h)*sin(tau*u)*sin(PI*u),u=>w*sin(PI*u));
    }
    // A hollow curl ends in a rolled lip of foam.
    for (let i=0; i<3; i++) {
      c.beginPath();
      c.ellipse(39, -6, 22-i*5, crest-i*2, 0, -PI*.9, PI*.62);
      c.strokeStyle = i ? "#bfffff" : "#429df9";
      c.lineWidth = i ? 1.4 : 4;
      c.stroke();
    }
    for (let j=0; j<12; j++) {
      const f = (j*.618+phase/tau)%1;
      dot(c,38+f*47+j*2,-5-19*sin(PI*f),sin(PI*f)*(j%3+1),"#ddffff");
    }
  });
  ridge(c,"#2589cf9a","#caffff",1.2,time);
}

function blossomWave(c, time) {
  repeat(c, 7, time, (step, phase) => {
    for (let i=0; i<3; i++) {
      const tilt = (i-1)*(11+5*cos(phase));
      brush(c,0,step,["#ffa1b8","#ffeabe","#ff7299"][i],
        u=>tilt*sin(PI*u),u=>1.45*sin(PI*u));
    }
    glow(c,0,0,34,21,"#ff885d");
    c.rotate(.15*sin(phase));
    for (let i=-2; i<=2; i++) {
      leaf(c,0,4,-PI/2+i*.62,22-3*abs(i)+2*sin(phase),5,
        ["#dd436c","#ffa6bd","#fff2df"]);
    }
    dot(c,0,2,4,"#fff5aa");
  });
  ridge(c,"#fa8b77a0","#ffeab0",1.15,time);
}

function venomWave(c, time) {
  repeat(c, 11, time, (step, phase,j) => {
    for (let k=0;k<6;k++) {
      const f=(phase/tau+k*.382)%1, r=(3+k%3*3)*sin(PI*f);
      const x=k*step/6, y=(k%2?-1:1)*19*f;
      dot(c,x,y,r+1,"#9adc4894");
      dot(c,x,y,r,"#28531eca");
      dot(c,x-r*.34,y-r*.43,r*.26,"#edffa8");
    }
    const bend = u => sin(PI*u)*(7*sin(phase+4*u)+3*cos(j));
    brush(c,0,step,"#385514",bend,u=>3+3*sin(PI*u));
    brush(c,0,step,"#b3de2c",bend,u=>2+1.7*sin(PI*u));
    brush(c,0,step,"#effe90",u=>bend(u)-1.6,u=>sin(PI*u));
  });
  ridge(c,"#43883280","#dcff67",.85,time);
}

function rosaryWave(c, time) {
  ridge(c,"#6e1d14","#ffa850",2.1,time);
  repeat(c,18,time,(step,phase,j)=>{
    const seal=j%6===0, r=seal?11:7.6;
    const y=3*sin(phase*3);
    if(seal) glow(c,0,y,26,23,"#ff9812");
    const g=c.createRadialGradient(-3,y-4,.5,0,y,r);
    g.addColorStop(0,seal?"#fff8ac":"#ff9c4b");
    g.addColorStop(.5,seal?"#ffa41f":"#aa3614");
    g.addColorStop(1,"#441419");
    dot(c,0,y,r+1.4,"#ffcb62");
    dot(c,0,y,r,g);
    dot(c,-3,y-4,1.65,"#fff6d2");
    for(const s of [-1,1]) {
      dot(c,s*14,y*.67,2.4,"#ffdf8b");
      brush(c,s*17,s*10,"#ffba4c",u=>y*(1-u),u=>1.8*sin(PI*u));
    }
  });
}

function reversalWave(c,time) {
  // Alternate the leading colour between two counter-rotating wakes.
  for(const s of [-1,1]) {
    const colors=s>0?["#8c231b","#ff5930","#ffdfa4"]:["#133977","#29cbee","#e2fcff"];
    repeat(c,3,time,step=>{
      const x=(time/tau-.5)*step*s;
      const bend=u=>s*10*cos(u*tau+time);
      for(let i=0;i<3;i++) {
        brush(c,x-step*.47*s,step*.94*s,colors[i],bend,
          u=>(8-3*i)*sin(PI*u)**.65*(.34+u),80);
      }
      const tip=x+step*.3*s;
      glow(c,tip,bend(.82),32,14,colors[1]);
      leaf(c,tip-12*s,bend(.82),s>0?.15:PI+.15,26,5,colors);
    });
  }
  ridge(c,"#b696c878","#fff6db",.8,time);
}

function starWave(c,time) {
  repeat(c,4,time,(step,phase)=>{
    let previous=[0,0];
    for(let i=1;i<=7;i++) {
      const x=i*step/7, y=i===7?0:12*sin(2.15*i)+3*cos(phase+i);
      const pulse=(.5+.5*cos(phase+i*2))**3;
      c.beginPath();
      c.moveTo(...previous);
      c.lineTo(x,y);
      c.lineWidth=1.1;
      c.strokeStyle="#a4c9ff";
      c.stroke();
      glow(c,x,y,13+16*pulse,14+11*pulse,"#6d80ff");
      dot(c,x,y,2+1.8*pulse,"#fffadc");
      for(let j=0;j<2;j++){
        c.save();
        c.translate(x,y);
        c.rotate(j * PI/2);
        const r=5+10*pulse;
        brush(c,-r,2*r,"#e8f6ff",()=>0,u=>1.9*sin(PI*u)**6);
        c.restore();
      }
      previous=[x,y];
    }
  });
  ridge(c,"#26389fc9","#819efc",1.5,time);
}

function scaleWave(c,time) {
  repeat(c,24,time,(step,phase,j)=>{
    const lift=2.5*cos(3*phase);
    c.translate(0,lift);
    for(const [r,ink] of [[13,"#ffb83d"],[11,"#57240b"],[7,"#d8720d"],[3,"#ffde74"]])
      brush(c,-step*.5,step,ink,u=>-5+10*sin(PI*u),u=>r*sin(PI*u)**.8);
    if(j%8===0) {
      glow(c,0,0,30,22,"#ff941a");
      for(const r of [12,8]) {
        c.beginPath();
        c.arc(0,0,r,0,tau);
        c.lineWidth=2.5;
        c.strokeStyle="#fff2a6";
        c.stroke();
      }
    }
  });
  ridge(c,"#a05216a5","#ffec9a",1,time);
}

function sinewWave(c,time) {
  repeat(c,6,time,(step,phase)=>{
    const depth=9+6*cos(phase);
    for(const s of [-1,1]) {
      for(let i=0;i<4;i++)
        brush(c,0,step,["#b38846","#ffd888","#fffbd2","#f5fffa"][i],
          u=>s*(depth-2*i)*sin(PI*u)**.7,u=>1.12+.27*sin(PI*u));
    }
    c.rotate(PI/4);
    for(const s of [-1,1]){
      c.strokeStyle="#fff4b0";
      c.lineWidth=2.2;
      c.strokeRect(s*4-6,s*4-6,12,12);
    }
  });
  ridge(c,"#d7a75f88","#ffffdf",.8,time);
}

// Star siphon. Keep the contact line at y=0. Positive y curls back toward the caster.
function siphonWave(c, time) {
  repeat(c, 10, time, (step, phase, j) => {
    const rng = random(669 + j); // Preserve the seed of the original ring artwork.
    glow(c, step * .5, 1, step, 22, "#993ade");
    const path = u => 3 + 19 * (1 - u) ** 2 + 2 * sin(7 * u + phase);
    for (const [color, width, offset] of [["#170d26", 9, 3], ["#49116d", 6, 0], ["#ae48f1", 2, -3]]) {
      brush(c, -15, step + 24, color, u => path(u) + offset, u => width * sin(PI * u));
    }
    for (let i = 0; i < 15; i++) {
      const x = rng() * step, length = 12 + rng() * 60, bend = rng() * 21;
      const w = .45 + rng() * 1.4;
      brush(c, x - 26, length, ["#271032", "#7728bd", "#df95ff", "#f7dfff"][i % 4],
        u => bend * (1 - u) ** 2 + 3 * sin(u * 5 + phase + i) + 3, u => w * sin(PI * u));
    }
    const x = step * .5 + 14 * sin(phase);
    glow(c, x, 0, 29, 13, "#ce73ff");
    brush(c, x - 25, 50, "#fff4ff", u => 1 - 2 * u, u => 1.55 * sin(PI * u));
  });
  for (const [width, color] of [[3, "#b365ffa0"], [1.5, "#eaaaff"], [.75, "#fffaff"]])
    brush(c, 0, circumference, color, () => 0, () => width);
}

// 天山六陽掌. Six warm solar-palm crests braid with frost-jade 生死符 currents.
function sixYangWave(c, time) {
  repeat(c, 6, time, (step, phase, j) => {
    const rng = random(346 + j);
    const pulse = .5 + .5 * cos(phase);
    glow(c, step * .5, -2, step * .68, 19 + 5 * pulse, "#ff7c24");
    const yang = u => -2 + (9 + 4 * pulse) * sin(PI * u) * sin(tau * u + phase);
    const yin = u => 3 + (10 + 3 * sin(phase)) * sin(PI * u) * cos(tau * u - phase);
    for (const [color, width] of [["#7c1c0b", 7.2], ["#ff6c1e", 4.1], ["#ffd160", 1.7]])
      brush(c, -16, step * 1.18, color, yang, u => width * sin(PI * u), 72);
    for (const [color, width] of [["#0f5a75", 4.6], ["#52dcff", 2.2], ["#e2ffff", .9]])
      brush(c, -12, step * 1.14, color, yin, u => width * sin(PI * u), 72);
    const sealX = step * .5 + 10 * sin(phase);
    const sealY = 1.5 * cos(phase);
    glow(c, sealX, sealY, 22, 13, "#6be8ff");
    glow(c, sealX, sealY, 15, 10, "#ffad38");
    c.save();
    c.translate(sealX, sealY);
    c.rotate(PI / 4 + .22 * sin(phase));
    c.fillStyle = "#52e4ff";
    c.fillRect(-5.2, -5.2, 10.4, 10.4);
    c.fillStyle = "#fff6c4";
    c.fillRect(-2.7, -2.7, 5.4, 5.4);
    c.restore();
    for (let i = 0; i < 10; i++) {
      const f = (rng() + phase / tau) % 1;
      const x = f * step;
      const y = (i % 2 ? -1 : 1) * (4 + 13 * rng()) * sin(PI * f);
      dot(c, x, y, (.9 + 1.1 * (i % 2)) * sin(PI * f), i % 3 ? "#ffe79b" : "#98f4ff");
    }
  });
  for (const [width, color] of [[3.2, "#ff993898"], [1.6, "#88f0ffcc"], [.85, "#fffbe0"]])
    brush(c, 0, circumference, color, () => 0, () => width, 180);
}

// 北冥神功. Abyssal northern-sea indigo curls inward with cerulean-jade inner qi.
function beimingWave(c, time) {
  repeat(c, 8, time, (step, phase, j) => {
    const rng = random(681 + j);
    glow(c, step * .5, 2, step * .9, 22, "#1988cc");
    const path = u => 2 + 18 * (1 - u) ** 2 + 2.4 * sin(6 * u - phase);
    for (const [color, width, offset] of [["#071734", 9.5, 3.5], ["#0e4a84", 6.2, .5], ["#2ec8e8", 2.4, -2.5]]) {
      brush(c, -18, step + 28, color, u => path(u) + offset, u => width * sin(PI * u), 72);
    }
    for (let i = 0; i < 14; i++) {
      const x = rng() * step, length = 14 + rng() * 58, bend = rng() * 20;
      const w = .45 + rng() * 1.35;
      brush(c, x - 24, length, ["#0c2856", "#1c80c4", "#66f2eb", "#e2fffc"][i % 4],
        u => bend * (1 - u) ** 2 + 3 * sin(u * 5 - phase + i) + 2.5, u => w * sin(PI * u));
    }
    const x = step * .5 + 12 * cos(phase);
    glow(c, x, 0, 26, 12, "#6cf6ee");
    brush(c, x - 24, 48, "#ecffff", u => .8 - 1.6 * u, u => 1.5 * sin(PI * u));
    for (let k = 0; k < 5; k++) {
      const f = (k * .382 + phase / tau) % 1;
      dot(c, f * step, 3 + 15 * (1 - f) ** 2, 1.35 * sin(PI * f), k % 2 ? "#c2ffff" : "#fff8cc");
    }
  });
  for (const [width, color] of [[3.2, "#35bce8a8"], [1.6, "#9afcf4"], [.8, "#f4ffff"]])
    brush(c, 0, circumference, color, () => 0, () => width, 180);
}

const casts = { 269: lionCast, 689: shenmenCast };
function cast(c, id, time) {
  casts[id](c, time);
}

const waves = {
  346: sixYangWave,
  677: siphonWave,
  681: beimingWave,
  269: roarWave, 297: sinewWave, 350: waterWave, 362: (c, t) => inkWave(c, 362, t),
  366: scaleWave, 390: solarWave, 505: starWave, 529: mirrorWave, 533: featherWave,
  537: silkWave, 593: venomWave, 613: blossomWave, 617: rosaryWave, 657: reversalWave,
  673: bambooWave,
};

function wave(c, id, time) {
  waves[id](c, time);
}

function inkWave(c, id, time) {
  const count = 2;
  const period = circumference / count;
  const rng = random(id);
  const gold = "#87ddf9";
  // Repeat entire motifs across the wrap. Each keeps its seed for every frame.
  for (let j = 0; j < count; j++) {
    const x = j * period, phase = time + j * tau / count * 3;
    for (const shift of [-circumference, 0, circumference]) {
      const at = x + shift;
      if (at < -period * 1.5 || at > circumference + period * .5) continue;
      glow(c, at, 0, period * .88, 24, gold);
      const body = j ? "#fffce1" : "#070f23", edge = j ? "#9cd1ef" : "#7bcbdb";
      const bend = t => -11 * sin(t * tau + phase);
      for (let i = 0; i < 10; i++) {
        brush(c, at - 8 * i, period * .98, i % 3 ? body : edge,
          t => bend(t) + (i - 5) * 3.4 * sin(PI * t + phase + i * .17),
          t => (i === 5 ? 11 : 1.45) * pow(sin(PI * t), .74), 100);
      }
      const y = bend(.8);
      glow(c, at + period * .8, y, 48, 21, edge);
      dot(c, at + period * .8, y, 12, body);
      dot(c, at + period * .8, y, 6, j ? "#0d192e" : "#fffbd6");
      for (let k = 0; k < 24; k++) {
        const f = (k * .618 + time / tau + j * .26) % 1;
        const d = (k % 2 ? -1 : 1) * (3 + 25 * f);
        const pos = at + period * ((k * .43 + j * .71) % 1) + 7 * sin(phase + k);
        dot(c, pos, d, sin(PI * f) * 2.2, k % 2 ? "#fffbd2" : gold);
      }
    }
  }
  // Thin uninterrupted contact ridge, plus split filaments with tapered gaps.
  for (let i = 0; i < 60; i++) {
    const x = rng() * circumference, len = 20 + 110 * rng(), y = (rng() - .5) * 33;
    for (const start of [x, x - circumference])
      brush(c, start, len, i % 2 ? gold : "#fff8d4", t => y + 3 * sin(4 * t + time + i),
        t => (.42 + .6 * abs(sin(i))) * sin(PI * t));
  }
  for (const [w, color] of [[1.4, gold + "ac"], [.65, "#ffffda"]]) {
    brush(c, 0, circumference, color, () => 0, u => w * (1 + .3 * sin(tau * count * u + time)), 200);
  }
}

function paint(id, phase, index, frames) {
  const oneShot = phase === "impact" || phase === "cast";
  const canvas = phase === "wave" ? createCanvas(128, 2 * circumference) :
    oneShot ? createCanvas(320, 320) : createCanvas(phase === "link" ? 512 : 128, 96);
  const c = canvas.getContext("2d");
  if (phase === "wave") {
    c.scale(2, 2);
    c.translate(32, 0);
    c.rotate(PI / 2);
  } else {
    c.translate(oneShot ? canvas.width / 2 : 0, canvas.height / 2);
    c.scale(2, 2);
  }
  const time = oneShot ? index / frames : tau * index / frames;
  ({ link, spark, wave, impact, cast })[phase](c, id, time);
  writeFileSync(join(process.argv[2], [id, phase, index].join("-") + ".png"), canvas.toBuffer("image/png"));
}

for (const [eft, layers] of Object.entries(JSON.parse(process.argv[3]))) {
  for (const [phase, frames] of Object.entries(layers)) {
    for (let i = 0; i < frames; i++) paint(Number(eft), phase, i, frames);
  }
}
