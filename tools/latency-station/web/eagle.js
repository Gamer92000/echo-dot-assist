/* Freedom units: the emblem in the corner and its eagle (tools/latency-station/web/index.html) */
"use strict";
/* The emblem's base: 13 stars in the Great Seal's glory, two crossed AR-15s, a ribbon.  Each part that moves alone
   is a <g> of its own: CSS/Web Animations transforms go on an outer group, the drawing's own transform on an inner
   one (a CSS transform replaces the attribute).  FR_CX, FR_CY: where the eagle sits, in the drawing's units */
const FR_VB = "0 0 240 222", FR_W = 240, FR_H = 222, FR_CX = 120, FR_CY = 96, FR_SY = 4;   /* FR_SY: the stars, above the head */
function frRifle() {                     /* an AR-15 in profile, muzzle at +x, 0..200 long, the receiver about x 54..102; solid, no gap the tail behind could show through */
  const st = "url(#fr-steel)";
  return `<path d="M0,-9 L7,-9 L40,-5 L40,5 L24,5 L7,14 L0,14 Z" fill="${st}"/>
    <rect x="39" y="-5" width="17" height="10" rx="1" fill="${st}"/>
    <path d="M54,-5 L94,-5 L94,6 L86,6 L82,10 L62,10 L58,6 L54,6 Z" fill="${st}"/>
    <path d="M60,6 L68,6 L64,25 L54,23 Z" fill="${st}"/>
    <path d="M66,7 L82,7 L81,10 Q73,16 67,12 Z" fill="#2a2f35"/>
    <path d="M68,8 Q73,16 81,10" fill="none" stroke="#5d646e" stroke-width="1.6"/>
    <path d="M74,8 L88,8 Q90,22 97,35 L84,40 Q78,25 74,8 Z" fill="${st}"/>
    <path d="M54,-5 L54,-11 L102,-11 L102,-5 Z" fill="${st}"/>
    <path d="M56,-11 L56,-14 L100,-14 L100,-11 Z" fill="#1c1f23"/>
    ${Array.from({ length: 11 }, (_, i) => `<rect x="${57 + i * 4}" y="-14" width="2" height="1.4" fill="#5d646e"/>`).join("")}
    <rect x="92" y="-6" width="12" height="11" fill="${st}"/>
    <rect x="102" y="-9" width="50" height="14" rx="3" fill="${st}"/>
    ${Array.from({ length: 6 }, (_, i) => `<rect x="${108 + i * 7}" y="-5" width="4" height="6" rx="2" fill="#2b3036"/>`).join("")}
    <path d="M146,-9 L149,-23 L153,-23 L156,-9 Z" fill="${st}"/>
    <rect x="152" y="-3" width="38" height="4" rx="1" fill="${st}"/>
    <rect x="188" y="-4.5" width="11" height="7" rx="1.5" fill="${st}"/>
    <path d="M0,-9 L7,-9 L40,-5 L54,-5 L54,-11 L102,-11 L102,-9 L152,-9" fill="none" stroke="#8b939e" stroke-width=".8" opacity=".7"/>`;
}
function freedomBase() {
  /* the Great Seal's glory: 13 stars, one for each of the original states, set as a six-pointed star (rows 1-4-3-4-1) */
  const d = 7.2, rows = [[0], [-1.5, -.5, .5, 1.5], [-1, 0, 1], [-1.5, -.5, .5, 1.5], [0]];
  const star = "M0,-3.4 L.8,-1.1 3.2,-1.1 1.3,.4 2,2.8 0,1.3 -2,2.8 -1.3,.4 -3.2,-1.1 -.8,-1.1 Z";
  const stars = rows.flatMap((r, j) => r.map(k => `<path d="${star}" transform="translate(${(FR_CX + k * d).toFixed(1)},${(FR_SY + (j - 2) * d * .87).toFixed(1)})"/>`)).join("");
  const rays = Array.from({ length: 24 }, (_, i) => { const a = i * 15 * Math.PI / 180;
    return `<path d="M${(FR_CX + 21 * Math.cos(a)).toFixed(1)},${(FR_SY + 21 * Math.sin(a)).toFixed(1)} L${(FR_CX + 31 * Math.cos(a)).toFixed(1)},${(FR_SY + 31 * Math.sin(a)).toFixed(1)}"/>`; }).join("");
  const rifle = (flip) => `<g class="fr-part fr-rifle${flip ? 2 : 1}"><g transform="translate(120,152)${flip ? " scale(-1,1)" : ""} rotate(-17) translate(-96,0) scale(.82)">${frRifle()}</g></g>`;
  return `<svg class="fr-base" viewBox="${FR_VB}" aria-hidden="true">
  <defs>
    <linearGradient id="fr-steel" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#5a616b"/><stop offset=".45" stop-color="#2f343a"/><stop offset="1" stop-color="#1b1e22"/></linearGradient>
    <radialGradient id="fr-glow"><stop offset="0" stop-color="#ffd76a" stop-opacity=".35"/><stop offset="1" stop-color="#ffd76a" stop-opacity="0"/></radialGradient>
    <linearGradient id="fr-rib" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#cf2a3b"/><stop offset="1" stop-color="#8f1825"/></linearGradient>
  </defs>
  <g class="fr-part fr-stars"><circle cx="${FR_CX}" cy="${FR_SY}" r="32" fill="url(#fr-glow)"/>
    <g stroke="#f2c94c" stroke-width="1" stroke-linecap="round" opacity=".55">${rays}</g><g fill="#ffe08a" stroke="#b8860b" stroke-width=".4">${stars}</g></g>
  ${rifle(false)}${rifle(true)}
  <g class="fr-part fr-ribbon">
    <path d="M22,196 L52,192 L46,204 L54,216 L24,214 Z" fill="#7d1520"/><path d="M218,196 L188,192 L194,204 L186,216 L216,214 Z" fill="#7d1520"/>
    <path d="M44,190 Q120,178 196,190 L196,212 Q120,200 44,212 Z" fill="url(#fr-rib)" stroke="#6a121b" stroke-width="1"/>
    <path d="M48,193 Q120,181.5 192,193" fill="none" stroke="#f4c542" stroke-width=".8" opacity=".8"/><path d="M48,209 Q120,197.5 192,209" fill="none" stroke="#f4c542" stroke-width=".8" opacity=".8"/>
    <path id="fr-mid" d="M44,201 Q120,189 196,201" fill="none"/>
    <text font-family="Georgia, 'Times New Roman', serif" font-weight="700" font-size="12.5" letter-spacing="1.8" fill="#fff8e7" dominant-baseline="central"><textPath href="#fr-mid" startOffset="50%" text-anchor="middle">FREEDOM UNITS</textPath></text>
  </g></svg>`;
}

/* The eagle in 3D for its flights: a model of polygons (body, head and legs as tubes of rings; wings of single
   feathers on shoulder, elbow and wrist; a tail fan), drawn in perspective on a canvas over the window in three flat
   tones with outlines: 3D that still looks drawn.  Bird units: x forward, y up (its back), z its right; wingspan
   about 2.6.  World: pixels, x right, y up, z toward the viewer; the camera at (W/2, H/2, ZC) looking down -z, so the
   plane z = 0 is the window.  Outlines without a line between neighbours of one colour: a tube's faces that look away
   are drawn dark and a line's width larger (they show as the rim around the ones that face the viewer), a feather is
   one polygon with its own line.  A wing is painted in a fixed order (flight feathers, coverts, arm), whole, before or
   after the body by which is nearer: no sorting inside it, so nothing flickers as it beats */
const E3 = (() => {
  const add = (a, b) => [a[0] + b[0], a[1] + b[1], a[2] + b[2]], sub = (a, b) => [a[0] - b[0], a[1] - b[1], a[2] - b[2]];
  const mul = (a, s) => [a[0] * s, a[1] * s, a[2] * s], dot = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
  const cross = (a, b) => [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]];
  const norm = a => { const l = Math.hypot(a[0], a[1], a[2]) || 1; return [a[0] / l, a[1] / l, a[2] / l]; };
  const mix = (a, b, t) => a + (b - a) * t, vmix = (a, b, t) => [mix(a[0], b[0], t), mix(a[1], b[1], t), mix(a[2], b[2], t)];
  const clamp01 = t => Math.max(0, Math.min(1, t)), smooth = t => { t = clamp01(t); return t * t * (3 - 2 * t); };
  const rot = (v, k, a) => { const c = Math.cos(a), s = Math.sin(a), d = dot(k, v), x = cross(k, v);
    return [v[0] * c + x[0] * s + k[0] * d * (1 - c), v[1] * c + x[1] * s + k[1] * d * (1 - c), v[2] * c + x[2] * s + k[2] * d * (1 - c)]; };
  const rotAt = (p, o, k, a) => add(o, rot(sub(p, o), k, a));
  /* quaternions [w, x, y, z] */
  const qRot = (q, v) => { const u = [q[1], q[2], q[3]], t = mul(cross(u, v), 2); return add(add(v, mul(t, q[0])), cross(u, t)); };
  const qBasis = (f, u, r) => {          /* columns: local x -> f, y -> u, z -> r (orthonormal, right-handed) */
    const [m00, m10, m20] = f, [m01, m11, m21] = u, [m02, m12, m22] = r, tr = m00 + m11 + m22;
    let s;
    if (tr > 0) { s = Math.sqrt(tr + 1) * 2; return [.25 * s, (m21 - m12) / s, (m02 - m20) / s, (m10 - m01) / s]; }
    if (m00 > m11 && m00 > m22) { s = Math.sqrt(1 + m00 - m11 - m22) * 2; return [(m21 - m12) / s, .25 * s, (m01 + m10) / s, (m02 + m20) / s]; }
    if (m11 > m22) { s = Math.sqrt(1 + m11 - m00 - m22) * 2; return [(m02 - m20) / s, (m01 + m10) / s, .25 * s, (m12 + m21) / s]; }
    s = Math.sqrt(1 + m22 - m00 - m11) * 2; return [(m10 - m01) / s, (m02 + m20) / s, (m12 + m21) / s, .25 * s];
  };
  const qSlerp = (a, b, t) => {
    let d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
    if (d < 0) { b = b.map(v => -v); d = -d; }
    if (d > .9995) { const r = a.map((v, i) => v + (b[i] - v) * t), l = Math.hypot(...r); return r.map(v => v / l); }
    const th = Math.acos(d), s = Math.sin(th);
    return a.map((v, i) => v * Math.sin((1 - t) * th) / s + b[i] * Math.sin(t * th) / s);
  };
  const ID = [1, 0, 0, 0];

  /* colours: three tones each (lit, half, shade) and the outline's */
  const col = (r, g, b, bands = [1, .82, .66], o) => { const c = [r, g, b], css = v => `rgb(${v.map(Math.round)})`;
    c.f = bands.map(m => css(c.map(v => Math.min(255, v * m)))); c.o = css(o || c.map(v => v * .34)); return c; };
  const WB = [1, .92, .82], WO = [142, 136, 124];
  const C = { body: col(78, 48, 23), prim: col(58, 35, 16, [1.12, .9, .72]), sec: col(72, 45, 22), cov: col(94, 60, 31), les: col(114, 74, 39),
    white: col(246, 243, 235, WB, WO), tail: col(246, 243, 235, WB, WO), beak: col(245, 190, 16, [1, .88, .76], [130, 90, 0]),
    foot: col(242, 183, 5, [1, .88, .76], [120, 84, 0]), talon: col(26, 24, 22, [1, 1, 1], [8, 8, 8]), eye: col(252, 226, 90, [1, 1, 1], [90, 66, 0]), cere: col(250, 208, 60, [1, .9, .78], [130, 90, 0]),
    jaw: col(226, 166, 10, [1, .88, .76], [120, 84, 0]), nostril: col(120, 84, 10, [1, 1, 1]),
    pupil: col(14, 14, 14, [1, 1, 1]), brow: col(58, 46, 30, [1, 1, 1]), red: col(190, 40, 56, [1, .9, .8]), blue: col(60, 59, 110, [1, .9, .8]),
    gold: col(232, 185, 35, [1, .9, .8]), stripe: col(244, 241, 234, [1, .92, .84]) };

  /* the body's sections [x, centre y, radius y, radius z]; the belly's height under a point, for what is painted on it */
  const BODY = [[-.40, 0, .035, .045], [-.32, -.005, .095, .105], [-.19, -.015, .14, .155], [-.02, -.01, .16, .17], [.12, .015, .14, .145], [.23, .05, .10, .10]];
  const bellyOf = (B, x, z) => { let i = 0; while (i < B.length - 2 && x > B[i + 1][0]) i++;
    const a = B[i], b = B[i + 1], t = clamp01((x - a[0]) / (b[0] - a[0])), rz = mix(a[3], b[3], t);
    return [x, mix(a[1], b[1], t) - mix(a[2], b[2], t) * Math.sqrt(Math.max(.04, 1 - z * z / (rz * rz))) - .004, z]; };

  /* the model at a pose: { body: polygons, wings: [right, left] each in painting order, ref: a point of each wing }.
     A polygon is { p: points in bird units, c: colour, k: kind, b: depth bias toward the viewer }; kinds: 0 a flat
     piece with an outline, 1 a face of a closed tube (wound to face outward), 2 paint on a surface (shown from its
     front only, no outline) */
  function model(P) {
    const body = [], wings = [[], []];
    let out = body;
    const cen = p => { let x = 0, y = 0, z = 0; for (const q of p) { x += q[0]; y += q[1]; z += q[2]; } return [x / p.length, y / p.length, z / p.length]; };
    const toward = (p, dir) => dot(cross(sub(p[1], p[0]), sub(p[2], p[0])), dir) < 0 ? p.reverse() : p;
    let host = 0, order = 0;
    const flat = (p, c, b = 0) => out.push({ p, c, k: 0, b });
    const solid = (p, c, inside, k = 1) => out.push({ p: toward(p, sub(cen(p), inside)), c, k, b: 0, h: host });
    const paint = (p, c, dir) => out.push({ p: toward(p, dir), c, k: 2, b: ++order, h: host });
    /* rings along x: sections [x, cy, ry, rz, colour of the stretch that ends here] */
    const loft = (secs, n, map, cap0, cap1) => {
      const rings = secs.map(([x, cy, ry, rz]) => Array.from({ length: n }, (_, j) => { const a = j / n * Math.PI * 2; return map([x, cy + ry * Math.cos(a), rz * Math.sin(a)]); }));
      const mids = secs.map(([x, cy]) => map([x, cy, 0]));
      for (let i = 0; i + 1 < rings.length; i++) { const inside = vmix(mids[i], mids[i + 1], .5);
        for (let j = 0; j < n; j++) { const j2 = (j + 1) % n; solid([rings[i][j], rings[i][j2], rings[i + 1][j2], rings[i + 1][j]], secs[i + 1][4], inside); } }
      if (cap0) solid(rings[0].slice(), secs[1][4], mids[1]);
      if (cap1) solid(rings[rings.length - 1].slice(), secs[secs.length - 1][4], mids[mids.length - 2]);
      return rings;
    };
    const same = p => p;
    /* a tube from a to b, radii ru along up and rv across it */
    const tube = (a, b, up, ru0, rv0, ru1, rv1, n, c, k = 1) => {
      const d = norm(sub(b, a)), u = norm(sub(up, mul(d, dot(up, d)))), v = cross(d, u), inside = vmix(a, b, .5);
      const ring = (o, ru, rv) => Array.from({ length: n }, (_, j) => { const t = j / n * Math.PI * 2; return add(o, add(mul(u, ru * Math.cos(t)), mul(v, rv * Math.sin(t)))); });
      const r0 = ring(a, ru0, rv0), r1 = ring(b, ru1, rv1);
      for (let j = 0; j < n; j++) { const j2 = (j + 1) % n; solid([r0[j], r0[j2], r1[j2], r1[j]], c, inside, k); }
    };
    /* two crossed strips from a to b: a thin limb */
    /* the two share their middle, so by depth alone they would trade places on rounding every frame: the second
       one a hair nearer, always */
    const bar = (a, b, n1, n2, w0, w1, c, bias = 0) => { for (const k of [n1, n2]) flat([add(a, mul(k, -w0)), add(b, mul(k, -w1)), add(b, mul(k, w1)), add(a, mul(k, w0))], c, k === n2 ? bias + 1e-4 : bias); };

    /* tail: nine white feathers fanned from under the rump, pitched down by tailPitch */
    const TB = [-.36, 0, 0];
    for (let i = 0; i < 9; i++) {
      const f = i / 8 - .5, ps = P.tailSpread * f, L = .37 - .08 * f * f * 4, w = .085;
      const d = [-Math.cos(ps), 0, Math.sin(ps)], n = [Math.sin(ps), 0, Math.cos(ps)], at = (l, s) => add(add(TB, mul(d, L * l)), mul(n, w * s));
      const pts = [at(0, -.3), at(.6, -.5), at(.92, -.36), at(1, 0), at(.92, .36), at(.6, .5), at(0, .3)];
      flat(pts.map(p => rotAt(p, TB, [0, 0, 1], P.tailPitch)), C.tail, .002 * (4 - Math.abs(i - 4)));
    }
    /* body: brown, a white collar under the head */
    host = 1;
    const pf = 1 + .2 * P.puff, B = BODY.map(([x, cy, ry, rz]) => [x, cy, ry * pf, rz * pf]);
    const belly = (x, z) => bellyOf(B, x, z);
    loft([B[0], [...B[1], C.body], [...B[2], C.body], [...B[3], C.body], [...B[4], C.body], [...B[5], C.white]], 12, same, true, true);
    /* the shield on its breast: seven pales under a blue chief, painted on the belly */
    { const zw = .092 * pf, top = .085, chief = -.005, down = [0, -1, 0];
      const foot = z => -.27 + .13 * Math.pow(Math.abs(z) / zw, 2.2);
      for (let i = 0; i < 7; i++) { const z0 = -zw + 2 * zw * i / 7, z1 = z0 + 2 * zw / 7, m = -.12;
        paint([belly(chief, z0), belly(chief, z1), belly(m, z1), belly(m, z0)], i % 2 ? C.stripe : C.red, down);
        paint([belly(m, z0), belly(m, z1), belly(foot(z1), z1), belly((foot(z0) + foot(z1)) / 2 - .012, (z0 + z1) / 2), belly(foot(z0), z0)], i % 2 ? C.stripe : C.red, down); }
      for (let i = 0; i < 3; i++) { const z0 = -zw + 2 * zw * i / 3, z1 = z0 + 2 * zw / 3;
        paint([belly(top, z0), belly(top, z1), belly(chief, z1), belly(chief, z0)], C.blue, down); } }
    /* hackles: the nape's white feathers, ragged over the dark body */
    host = 0;
    { const at = (x, a, lift) => { let i = 0; while (i < B.length - 2 && x > B[i + 1][0]) i++;
        const p = B[i], q = B[i + 1], t = clamp01((x - p[0]) / (q[0] - p[0]));
        return [x, mix(p[1], q[1], t) + mix(p[2], q[2], t) * lift * Math.cos(a), mix(p[3], q[3], t) * lift * Math.sin(a)]; };
      for (let j = 0; j < 10; j++) { const a = (j + .5) / 10 * Math.PI * 2, len = j % 2 ? .15 : .11;
        flat([at(.22, a - .36, 1.04), at(.22 - len * .45, a - .3, 1.05), at(.22 - len, a + (j % 3 - 1) * .06, 1.05), at(.22 - len * .45, a + .3, 1.05), at(.22, a + .36, 1.04)], C.white, .05); } }
    /* head about its middle H, 1.05 times life size in flight, 1.0 perched; its own rotation
       P.head.  A bald eagle's, not a
       gull's: a flat crown over a wedge, a shelf of a brow over each eye and the eye cut by its shadow, a deep beak
       whose upper half hooks down past the lower one, the gape drawn back to under the eye */
    host = 2;
    const hs = 1.05 - .05 * P.puff, H = [.3 + .03 * P.puff, .075, 0], hd = p => add(H, qRot(P.head, [(p[0] - .06) * hs, p[1] * hs, p[2] * hs]));
    const ringOf = (n, at) => Array.from({ length: n }, (_, j) => at(Math.cos(j / n * Math.PI * 2), Math.sin(j / n * Math.PI * 2)));
    const skin = (rings, mids, cols, cap0, cap1) => { const n = rings[0].length;
      for (let i = 0; i + 1 < rings.length; i++) { const inside = vmix(mids[i], mids[i + 1], .5);
        for (let j = 0; j < n; j++) { const j2 = (j + 1) % n; solid([rings[i][j], rings[i][j2], rings[i + 1][j2], rings[i + 1][j]], cols[i], inside); } }
      if (cap0) solid(rings[0].slice(), cols[0], mids[1]);
      if (cap1) solid(rings[rings.length - 1].slice(), cols[cols.length - 1], mids[mids.length - 2]); };
    /* skull: [x, centre y, radius up, radius down, radius z]; the top squared off */
    const SK = [[-.09, 0, .05, .055, .06], [-.055, .004, .084, .094, .096], [.005, .008, .1, .108, .106], [.07, .012, .1, .1, .1], [.125, .014, .09, .084, .082], [.172, .012, .07, .06, .058]];
    skin(SK.map(([x, cy, ru, rd, rz]) => ringOf(12, (c, s) => hd([x, cy + (c >= 0 ? ru * Math.pow(c, .6) : -rd * Math.pow(-c, .85)), rz * Math.sign(s) * Math.pow(Math.abs(s), .8)]))),
      SK.map(([x, cy]) => hd([x, cy, 0])), SK.map(() => C.white), true, true);
    /* upper mandible along a line that bends down: [x, y, the line's angle, half height, half width]; cere first */
    const UM = [[.16, .02, 0, .046, .05], [.212, .02, -.08, .046, .043], [.258, .008, -.55, .041, .033], [.288, -.024, -1.15, .031, .021], [.298, -.062, -1.55, .017, .01]];
    const um = UM.map(([x, y, a, rh, rz]) => ringOf(8, (c, s) => hd([x - Math.sin(a) * rh * c, y + Math.cos(a) * rh * c, rz * s])));
    skin(um, UM.map(([x, y]) => hd([x, y, 0])), [C.cere, C.beak, C.beak, C.beak], false, false);
    const tip = hd([.293, -.108, 0]), last = um[um.length - 1], bin = hd([.296, -.05, 0]);
    for (let j = 0; j < last.length; j++) solid([last[j], last[(j + 1) % last.length], tip], C.beak, bin);
    /* lower mandible, short under it */
    const LM = [[.15, -.04, .02, .042], [.215, -.04, .018, .032], [.262, -.036, .008, .012]];
    skin(LM.map(([x, cy, ry, rz]) => ringOf(6, (c, s) => hd([x, cy + ry * c, rz * s]))), LM.map(([x, cy]) => hd([x, cy, 0])), [C.jaw, C.jaw], false, true);
    for (const s of [1, -1]) {
      const dir = qRot(P.head, [.1, .15, s]), zs = x => s * (.094 - (x - .1) * .28);
      const disc = (x, y, r, n) => Array.from({ length: n }, (_, j) => { const a = j / n * Math.PI * 2; return hd([x + r * Math.cos(a), y + r * Math.sin(a), zs(x + r * Math.cos(a))]); });
      paint(disc(.128, .036, .026, 8), C.eye, dir); paint(disc(.135, .033, .012, 6), C.pupil, dir);
      paint([hd([.078, .074, zs(.078)]), hd([.168, .05, zs(.168)]), hd([.166, .04, zs(.166)]), hd([.085, .062, zs(.085)])], C.brow, dir);      /* the brow's shadow across the eye */
      paint([hd([.125, -.014, zs(.125) * .97]), hd([.178, -.014, zs(.178)]), hd([.178, -.024, zs(.178)])], C.brow, dir);                              /* the gape */
      paint(disc(.2, .034, .008, 5).map((p, j) => add(p, mul(qRot(P.head, [0, 0, s]), -.022 * hs))), C.nostril, dir);
      out.push({ p: [hd([.05, .088, .078 * s]), hd([.175, .064, .05 * s]), hd([.172, .05, .082 * s]), hd([.075, .07, .118 * s])], c: C.white, k: 0, b: .01 });   /* the brow's shelf */
    }
    host = 0;
    for (const side of [1, -1]) {
      const z = [0, 0, side], dA = a => [Math.cos(a), Math.sin(a), 0];
      const hip = [-.21, -.085, .08 * side], d1 = norm(add(dA(P.leg[0]), mul(z, .16))), d2 = norm(add(dA(P.leg[1]), mul(z, .1)));
      const knee = add(hip, mul(d1, .15)), ankle = add(knee, mul(d2, .125)), front = [-Math.sin(P.leg[1]), Math.cos(P.leg[1]), 0];
      tube(hip, add(knee, mul(d2, .03)), [0, 0, 1], .075, .07, .034, .034, 6, C.body);
      bar(knee, ankle, front, z, .023, .021, C.foot);
      const curl = P.toes * 1.05, sp = mix(.3, .62, P.toes);
      for (const [fw, s] of [[1, -1], [1, 0], [1, 1], [-1, 0]]) {
        const cu = fw > 0 ? curl : -mix(.5, 1.5, P.toes), base = add(mul(d2, Math.cos(cu)), mul(front, Math.sin(cu)));
        const dir = norm(add(base, mul(z, sp * s))), len = fw > 0 ? (s ? .088 : .1) : .06;
        const end = add(ankle, mul(dir, len)), hook = norm(add(mul(dir, .55), mul(vmix(front, d2, fw > 0 ? P.toes : 1), fw > 0 ? .8 : .9)));
        const side2 = norm(cross(dir, hook));
        bar(ankle, end, hook, side2, .017, .014, C.foot, .002);
        flat([add(end, mul(hook, -.014)), add(end, mul(hook, .016)), add(add(end, mul(dir, .028)), mul(hook, .045))], C.talon, .004);
        flat([add(end, mul(side2, -.012)), add(end, mul(side2, .012)), add(add(end, mul(dir, .028)), mul(hook, .045))], C.talon, .004);
      }
    }
    /* wings: laid out flat as a plan (s outward, c backward) on shoulder, elbow, wrist and hand, the plan then swept
       about y and flapped about x at the shoulder, the hand bent again at the wrist.  Folding turns the bones against
       each other in the plan and the feathers follow: the primaries fan from the hand, the secondaries stand off the
       forearm */
    const ref = [];
    for (const side of [1, -1]) {
      out = wings[side > 0 ? 0 : 1];
      const Wg = side > 0 ? P.wr : P.wl, S = [.1, .065, .115 * side], f = Wg.fold;
      const a1 = mix(.3, 1.15, f), a2 = mix(-.22, -1.05, f), a3 = a2 + mix(.3, 2.95, Wg.wrist);
      const d2 = a => [Math.cos(a), Math.sin(a)], p2 = (o, d, l) => [o[0] + d[0] * l, o[1] + d[1] * l], l2 = (a, b, t) => [mix(a[0], b[0], t), mix(a[1], b[1], t)];
      const P0 = [0, 0], P1 = p2(P0, d2(a1), .24), P2 = p2(P1, d2(a2), .33), P3 = p2(P2, d2(a3), .2);
      const toL = ([s, c, h = 0]) => [S[0] - c, S[1] + h, S[2] + side * s];
      const sweepK = [0, 1, 0], flapK = [1, 0, 0], chord = rot(flapK, sweepK, -Wg.sweep * side);
      const arm = p => rotAt(rotAt(toL(p), S, sweepK, -Wg.sweep * side), S, flapK, -Wg.flap * side);
      const Wp = arm(P2), hk = rot(chord, flapK, -Wg.flap * side);
      const hand = p => rotAt(arm(p), Wp, hk, -Wg.hand * side);
      const aS = v => Math.PI / 2 + .14 * v - (1 - v) * .4 * (1 - f) + (a2 + .22) * .6 * (1 - Wg.wrist);           /* a secondary's direction, wrist 0 .. elbow 1 */
      const aP = u => mix(a3 + .05 + (1 - Wg.spread) * .5, aS(0) - .1, Math.pow(u, .9));   /* a primary's, outermost 0 */
      const feather = (base, a, L, w, map, c, b) => { const d = d2(a), n = [-d[1], d[0]], at = (l, s) => map([base[0] + d[0] * L * l + n[0] * w * s, base[1] + d[1] * L * l + n[1] * w * s]);
        flat([at(0, -.32), at(.55, -.5), at(.9, -.36), at(1, 0), at(.9, .36), at(.55, .5), at(0, .32)], c, b); };
      const PL = [.43, .5, .52, .51, .5, .485, .475, .47, .47];
      for (let i = 0; i < 9; i++) feather(l2(P3, P2, i / 8 * .95), aP(i / 8), PL[i], i < 5 ? .052 : .074, hand, C.prim);
      for (let j = 0; j < 9; j++) feather(l2(P2, P1, j / 8), aS(j / 8), mix(.47, .45, j / 8), .085, arm, C.sec);
      for (let j = 1; j <= 3; j++) feather(l2(P1, P0, j / 3.3), aS(1) + .1 * j, mix(.43, .3, j / 3), .09, arm, C.sec);
      for (let i = 0; i < 5; i++) feather(l2(P3, P2, (i + .5) / 5), aP((i + .5) / 5), .22, .075, hand, C.cov);
      for (let j = 0; j < 6; j++) feather(l2(P2, P1, j / 5), aS(j / 5), .26, .1, arm, C.cov);
      for (let j = 1; j <= 2; j++) feather(l2(P1, P0, j / 2.4), aS(1) + .12 * j, .22, .1, arm, C.cov);
      /* the lesser coverts as one scalloped band along the bones */
      const band = [P0, P1, P2];
      for (let i = 0; i <= 8; i++) { const t = i / 8, on = t < .55 ? l2(P2, P1, t / .55) : l2(P1, P0, (t - .55) / .45);
        band.push(p2(on, d2(aS(Math.min(1, t / .55)) + (t > .55 ? .25 : 0)), i % 2 ? .135 : .105)); }
      flat(band.map(arm), C.les);
      flat([P2, P3, p2(P3, d2(aP(0) + .5), .03), p2(l2(P3, P2, .5), d2(aP(.5)), .075), p2(P2, d2(aP(1)), .09)].map(hand), C.les);
      const up = sub(arm([0, 0, 1]), arm([0, 0, 0]));
      tube(arm(P0), arm(P1), up, .03, .045, .026, .04, 5, C.les, 3); tube(arm(P1), arm(P2), up, .026, .04, .02, .03, 5, C.les, 3);
      tube(hand(P2), hand(P3), sub(hand([0, 0, 1]), hand([0, 0, 0])), .02, .03, .009, .013, 5, C.les, 3);
      ref.push(arm(l2(P1, P2, .4)));
    }
    return { body, wings, ref };
  }

  /* wing poses.  beat: phase 0 the top of the stroke, .5 the bottom; the hand lags behind the arm, and on the way up
     the wrist bends and the primaries close and sweep back */
  const beat = (p, amp = 1) => { const c = Math.cos(2 * Math.PI * p), s = Math.sin(2 * Math.PI * p), up = Math.max(0, -s);
    return { flap: amp * (.14 + .8 * c), fold: up * .5, wrist: up * .5, hand: amp * (.34 * s - .1 * up), sweep: .04 + up * .3, spread: 1 - up * .55 }; };
  const GLIDE = { flap: .16, fold: .03, wrist: .03, hand: .12, sweep: .06, spread: 1 };
  const FLARE = { flap: .5, fold: .1, wrist: .05, hand: .2, sweep: -.35, spread: 1.05 };
  const PERCH_WING = { flap: 0, fold: .6, wrist: -.06, hand: 0, sweep: -.8, spread: 1 };
  const mixWing = (a, b, t) => ({ flap: mix(a.flap, b.flap, t), fold: mix(a.fold, b.fold, t), wrist: mix(a.wrist, b.wrist, t), hand: mix(a.hand, b.hand, t), sweep: mix(a.sweep, b.sweep, t), spread: mix(a.spread, b.spread, t) });

  /* the perched, heraldic pose: upright, its breast to the viewer, head turned to its left (the viewer's right) */
  const LEAN = .1, perchQ = to => {      /* to: the unit vector from the perch to the camera: it faces that, not the window */
    const f0 = norm(sub([0, 1, 0], mul(to, to[1]))), f = add(mul(f0, Math.cos(LEAN)), mul(to, Math.sin(LEAN))), u = sub(mul(f0, Math.sin(LEAN)), mul(to, Math.cos(LEAN)));
    return qBasis(f, u, cross(f, u)); };
  const PERCH_Q = perchQ([0, 0, 1]);
  const HEAD_TURN = qBasis([0, 0, -1], [1, 0, 0], [0, -1, 0]);
  const TRAIL = [Math.PI + .16, Math.PI - .02], REACH = [-1.7, -1.15], STAND = [Math.PI + 1.2, Math.PI - .7];
  const pose = (w, o = {}) => ({ wr: w, wl: w, head: ID, tailSpread: .5, tailPitch: .03, leg: TRAIL, toes: 0, puff: 0, ...o });
  const PERCH = pose(PERCH_WING, { head: HEAD_TURN, leg: STAND, toes: 1, puff: 1, tailSpread: 1.15, tailPitch: -.5 });
  const ANCHOR = [0, 0, 0];             /* the point of the bird that sits on the perch point: the drawn bird's centre */

  /* drawing */
  const LIGHT = norm([-.4, .72, .56]);
  const WING_UP = .5, WING_AHEAD = .9;      /* how much seeing the back, and the front (only that: from behind nothing), count against the side */
  function draw(ctx, W, H, ZC, bird) {
    const { pos, q, k, P } = bird, M = model(P);
    const X = mul(qRot(q, [1, 0, 0]), k), Y = mul(qRot(q, [0, 1, 0]), k), Z = mul(qRot(q, [0, 0, 1]), k);
    const tw = p => [pos[0] + X[0] * p[0] + Y[0] * p[1] + Z[0] * p[2], pos[1] + X[1] * p[0] + Y[1] * p[1] + Z[1] * p[2], pos[2] + X[2] * p[0] + Y[2] * p[1] + Z[2] * p[2]];
    const cx = W / 2, cy = H / 2, lw = Math.max(.9, Math.min(3.4, k * ZC / Math.max(60, ZC - pos[2]) * .0105));
    const prep = pl => {
      const n = pl.p.length, s = new Array(n * 2);
      let mx = 0, my = 0, mz = 0, w0, w1, w2;
      for (let i = 0; i < n; i++) { const w = tw(pl.p[i]), d = ZC - w[2];
        if (d < 24) return null;
        const sc = ZC / d; s[i * 2] = cx + (w[0] - cx) * sc; s[i * 2 + 1] = cy - (w[1] - cy) * sc;
        mx += w[0]; my += w[1]; mz += w[2]; if (i === 0) w0 = w; else if (i === 1) w1 = w; else if (i === 2) w2 = w; }
      mx /= n; my /= n; mz /= n;
      let nr = cross(sub(w1, w0), sub(w2, w0));
      const v = [cx - mx, cy - my, ZC - mz], front = dot(nr, v) > 0;
      if (pl.k === 2 && !front) return null;
      if (!front) nr = mul(nr, -1);
      const i = dot(norm(nr), LIGHT);
      if (pl.k === 3 && !front) return null;
      return { s, c: pl.c, k: pl.k, h: pl.h, o: pl.b, hull: pl.k === 1 && !front, band: i > .42 ? 0 : i > -.05 ? 1 : 2, depth: Math.hypot(v[0], v[1], v[2]) - (pl.k === 2 ? 0 : pl.b * k) };
    };
    const path = it => { const s = it.s; ctx.beginPath(); ctx.moveTo(s[0], s[1]); for (let i = 2; i < s.length; i += 2) ctx.lineTo(s[i], s[i + 1]); ctx.closePath(); };
    const put = it => {
      path(it);
      if (it.hull) { ctx.fillStyle = ctx.strokeStyle = it.c.o; ctx.lineWidth = lw * 2; ctx.fill(); ctx.stroke(); return; }
      const f = it.c.f[it.band]; ctx.fillStyle = f; ctx.fill();
      if (it.k === 0) { ctx.strokeStyle = it.c.o; ctx.lineWidth = lw; } else { ctx.strokeStyle = f; ctx.lineWidth = .7; }
      ctx.stroke();
    };
    const wing = list => {                 /* in its order: feathers, then the arm's far faces, then its near ones */
      const its = list.map(prep).filter(Boolean);
      for (const it of its) if (it.k === 0) put(it);
      for (const it of its) if (it.hull) put(it);
      for (const it of its) if ((it.k === 1 || it.k === 3) && !it.hull) put(it);
    };
    ctx.lineJoin = "round";
    const cam = [cx, cy, ZC], dist = p => { const w = tw(p); return Math.hypot(w[0] - cam[0], w[1] - cam[1], w[2] - cam[2]); };
    /* a wing before the whole body or after it, by where the viewer is, never by the beat.  A wing hangs from the
       shoulder on the back: seen from below or ahead the body hides its root, from above or behind it lies over the
       back, side on the near one is in front.  By a point of the wing against the body's middle the beat swapped
       them every stroke wherever the two were about as far off: the wings over the head flying at the viewer, one
       wing in and out on every beat taking off */
    const tc = sub(cam, pos), tn = Math.hypot(tc[0], tc[1], tc[2]), vx = dot(tc, X) / (tn * k), vy = dot(tc, Y) / (tn * k), vz = dot(tc, Z) / (tn * k);
    const near = [1, -1].map(s => s * vz + WING_UP * vy - WING_AHEAD * Math.max(0, vx) > 0);
    for (let i = 0; i < 2; i++) if (!near[i]) wing(M.wings[i]);
    const its = M.body.map(prep).filter(Boolean), nearest = [0, 1e9, 1e9];
    for (const it of its) if (it.k === 1 && !it.hull && it.h && it.depth < nearest[it.h]) nearest[it.h] = it.depth;
    for (const it of its) if (it.k === 2) it.depth = nearest[it.h] - .001 * it.o;    /* paint: right after the nearest face of what it is on */
    its.sort((a, b) => b.depth - a.depth);
    for (const it of its) put(it);
    for (let i = 0; i < 2; i++) if (near[i]) wing(M.wings[i]);
  }

  /* screen point + depth -> world */
  const world = (W, H, ZC, sx, sy, z) => { const s = ZC / (ZC - z); return [W / 2 + (sx - W / 2) / s, H / 2 - (sy - H / 2) / s, z]; };
  /* how wide the perched pose is in bird units, seen from the front (for its size to match the drawn emblem) */
  const perchWidth = (() => { let lo = 1e9, hi = -1e9; const M = model(PERCH);
    for (const pl of [...M.body, ...M.wings[0], ...M.wings[1]]) for (const p of pl.p) { const x = qRot(PERCH_Q, p)[0]; lo = Math.min(lo, x); hi = Math.max(hi, x); }
    return hi - lo; })();
  const FIT = .84;                       /* the drawn bird is this part of what kFor is asked for */
  const span = 2.6;                      /* extended wingspan, bird units */

  /* The way: a uniform cubic B-spline through control points (C2: no corner, no step in the curvature; inside its
     points' hull, so no loop at a point), measured by its length.  The motion is a speed over the distance flown,
     not places at times: each control point names a cruising speed (blended as the curve is), a turn takes it down
     to what its curvature allows (speed^2 x curvature <= aLat), and a start from rest or a stop follows
     c x distance^(2/3): the acceleration itself begins or ends at zero.  All of it integrated once into a table of
     distance per 1/240 s; the bank is the turn's own (lateral acceleration against a stand-in for gravity),
     smoothed over a quarter second.  Units: U = one wingspan in px, speeds in U/s */
  function route(pts, speeds, U, o) {
    const n = pts.length - 3, M = 24, us = [0], ss = [0];
    const bas = t => { const t2 = t * t, t3 = t2 * t; return [(1 - 3 * t + 3 * t2 - t3) / 6, (4 - 6 * t2 + 3 * t3) / 6, (1 + 3 * t + 3 * t2 - 3 * t3) / 6, t3 / 6]; };
    const b1 = t => [-(1 - t) * (1 - t) / 2, (3 * t * t - 4 * t) / 2, (1 + 2 * t - 3 * t * t) / 2, t * t / 2], b2 = t => [1 - t, 3 * t - 2, 1 - 3 * t, t];
    const ev = (u, B, of = pts) => { const i = Math.max(0, Math.min(n - 1, Math.floor(u))), w = B(u - i); let r = of[i].length ? [0, 0, 0] : 0;
      for (let j = 0; j < 4; j++) r = of[i].length ? add(r, mul(of[i + j], w[j])) : r + of[i + j] * w[j]; return r; };
    const p = u => ev(u, bas), d1 = u => ev(u, b1), d2 = u => ev(u, b2);
    let last = p(0);
    for (let i = 1; i <= n * M; i++) { const q = p(i / M), d = sub(q, last); us.push(i / M); ss.push(ss[i - 1] + Math.hypot(d[0], d[1], d[2])); last = q; }
    const L = ss[ss.length - 1];
    const uOf = s => { if (s <= 0) return 0; if (s >= L) return n; let lo = 0, hi = ss.length - 1;
      while (hi - lo > 1) { const m = (lo + hi) >> 1; if (ss[m] <= s) lo = m; else hi = m; }
      return us[lo] + (us[hi] - us[lo]) * (s - ss[lo]) / (ss[hi] - ss[lo] || 1); };
    const sOf = u => { const x = Math.max(0, Math.min(n, u)) * M, i = Math.min(ss.length - 2, Math.floor(x)); return ss[i] + (ss[i + 1] - ss[i]) * (x - i); };
    /* the curvature vector d2p/ds2 (toward the turn's centre, 1 / radius long) */
    const curv = u => { const a = d1(u), b = d2(u), l2 = dot(a, a); if (l2 < 1e-6) return [0, 0, 0]; return mul(sub(b, mul(a, dot(a, b) / l2)), 1 / l2); };
    const tan = u => { let a = d1(Math.max(1e-4, Math.min(n - 1e-4, u))); if (dot(a, a) < 1e-12) a = sub(p(n), p(n - .05)); return norm(a); };
    const smin = (a, b) => Math.pow(Math.pow(a, -4) + Math.pow(b, -4), -.25);
    const vOf = s => { const u = uOf(s), k = curv(u), kl = Math.hypot(k[0], k[1], k[2]) * U;
      let v = ev(u, bas, speeds);
      if (kl > 1e-4) v = smin(v, Math.sqrt(o.aLat / kl));
      if (o.stop) v = smin(v, o.stop * Math.pow(Math.max(0, L - s) / U, 2 / 3));
      if (o.start) v = smin(v, o.start * Math.pow(Math.max(0, s) / U, 2 / 3));
      return v * U; };
    const dt = 1 / 240, S = [o.start ? .02 : 0];
    for (let i = 0; i < 240 * 30; i++) { const s = S[i], h = s + vOf(s) * dt / 2, s2 = Math.min(L, s + vOf(Math.min(L, h)) * dt);
      S.push(s2); if (L - s2 < (o.stop ? .03 : 1e-9)) { S.push(L); break; } }
    const T = (S.length - 1) * dt, sAt = t => { const x = Math.max(0, Math.min(S.length - 1.0001, t / dt)), i = Math.floor(x); return S[i] + (S[i + 1] - S[i]) * (x - i); };
    /* the bank the turn asks for at each step, then smoothed (twice a running mean of +-.12 s) */
    let bank = S.map((s, i) => { const u = uOf(s), t = tan(u), v = (S[Math.min(S.length - 1, i + 1)] - S[Math.max(0, i - 1)]) / (2 * dt);
      const r = cross(t, [0, 1, 0]), rl = Math.hypot(r[0], r[1], r[2]); if (rl < 1e-3) return 0;
      return Math.atan(dot(curv(u), r) / rl * v * v / (o.g * U)); });
    for (let pass = 0; pass < 2; pass++) { const w = 29, src = bank, acc = [0]; for (const b of src) acc.push(acc[acc.length - 1] + b);
      bank = src.map((_, i) => { const a = Math.max(0, i - w), b = Math.min(src.length - 1, i + w); return (acc[b + 1] - acc[a]) / (b - a + 1); }); }
    const bankAt = t => { const x = Math.max(0, Math.min(bank.length - 1.0001, t / dt)), i = Math.floor(x); return bank[i] + (bank[i + 1] - bank[i]) * (x - i); };
    return { L, T, at: t => { const u = uOf(sAt(t)); return { p: p(u), tan: tan(u), bank: bankAt(t) }; }, timeOf: u => { const s = sOf(u); let lo = 0, hi = S.length - 1;
      while (hi - lo > 1) { const m = (lo + hi) >> 1; if (S[m] <= s) lo = m; else hi = m; } return lo * dt; } };
  }
  const keyed = (ks, t) => { if (t <= ks[0][0]) return ks[0][1];
    for (let i = 0; i + 1 < ks.length; i++) if (t <= ks[i + 1][0]) return mix(ks[i][1], ks[i + 1][1], smooth((t - ks[i][0]) / (ks[i + 1][0] - ks[i][0])));
    return ks[ks.length - 1][1]; };
  /* the bird along its way: nose along v, pitched up by pitch against it, banked (right wing down) by bank */
  const heading = (v, pitch, bank) => {
    const f0 = norm(v), r0 = norm(cross(f0, [0, 1, 0])), u0 = cross(r0, f0);
    const f = add(mul(f0, Math.cos(pitch)), mul(u0, Math.sin(pitch))), u1 = sub(mul(u0, Math.cos(pitch)), mul(f0, Math.sin(pitch)));
    const r = sub(mul(r0, Math.cos(bank)), mul(u1, Math.sin(bank)));
    return qBasis(f, cross(r, f), r);
  };

  /* the flight in: g = { W, H, perch: [sx, sy] screen point of the bird's centre, k: bird units -> px at z 0 }.
     Depths as f, the wingspan's part of the window's height there.  Returns { at(t), T, ZC, behindFrom: from this
     time on the bird is behind the window's plane (z < 0) until it sits, and at that time far from the emblem on
     the screen: where the page puts the emblem over it } */
  function flightIn(g) {
    const { W, H, k } = g, ZC = 2.2 * H, [px, py] = g.perch, U = span * k, cam = [W / 2, H / 2, ZC];
    const at3 = (sx, sy, f) => world(W, H, ZC, sx, sy, ZC * (1 - U / (f * H)));
    const P0 = world(W, H, ZC, px, py, 0), to = norm(sub(cam, P0)), PERCH_Q = perchQ(to), seat = sub(P0, mul(qRot(PERCH_Q, ANCHOR), k));
    /* behind the perch: D along the line of sight through it (away from the viewer), L to the viewer's left of that
       line, Y up, in wingspans.  On that line the bird stays on the perch's own point of the screen: straight
       behind the guns as the viewer sees it, and the nose it arrives with is the perched pose's own */
    const away = mul(to, -1), left = norm(cross([0, 1, 0], away)), up = cross(away, left);
    const rel = (D, Lf, Y) => add(seat, add(mul(away, D * U), add(mul(left, Lf * U), mul(up, Y * U))));
    const K0 = at3(-1.35 * H, .98 * H, 2.6), K1 = at3(W * .5, .55 * H, 1.3);
    const pts = [
      [sub(mul(K0, 2), K1), 1.5], [K0, 1.5],               /* over the viewer's left shoulder, climbing away to the right */
      [K1, 1.55], [at3(W + .45 * H, .37 * H, .78), 2.4],
      [at3(W + .85 * H, .2 * H, .47), 7],                 /* around to the left, out of sight */
      [at3(W + .12 * H, .22 * H, .3), 7],                 /* back in at the right edge, heading left behind the perch */
      [rel(1.9, 1.5, 1.9), 6.5], [rel(3.4, 4.0, 1.8), 6.5],    /* one turn to the right, all the way round, far behind the guns */
      [rel(5.6, 4.7, 1.5), 6.5], [rel(7.6, 3.5, 1.1), 6.5], [rel(8.1, 1.3, .6), 6.5], [rel(7.0, .15, .22), 6.5],
      [rel(5.6, 0, .04), 6.5], [rel(4.3, 0, 0), 6.5], [rel(3.0, 0, 0), 6], [rel(1.8, 0, 0), 6], [rel(.8, 0, 0), 6],   /* and in along the line */
      [seat, 5], [seat, 5], [seat, 5],
    ];
    const R = route(pts.map(p => p[0]), pts.map(p => p[1]), U, { aLat: 26, g: 15, stop: 3.6 });
    /* times of the flight's parts, from where the bird is on its way (control point i is nearest at u = i - 1) */
    const tOut = R.timeOf(2.4), tBack = R.timeOf(4), tTurn = R.timeOf(6.3), tLine = R.timeOf(11), TL = R.T, T = TL + .4;
    const behindFrom = R.timeOf(5.6);
    const bankK = [[0, .62], [tOut, .5], [tOut + .35, 0]];                          /* close by, its back shown more than the turn alone would */
    const pitchK = [[0, .2], [tOut, .16], [tBack, .05], [TL - .85, .05], [TL - .05, Math.PI / 2 - LEAN]];   /* against its way; the flare rears it up */
    const phase = t => t < tOut ? .1 + t / .72 : .1 + tOut / .72 + (t - tOut) / .56;
    function at(t) {
      const r = R.at(Math.min(t, TL)), q = t >= TL ? PERCH_Q : heading(r.tan, keyed(pitchK, t), r.bank + keyed(bankK, t));
      const flare = smooth((t - (TL - .95)) / .4), fold = smooth((t - (TL - .15)) / .35);
      /* wing beats: slow and deep close by, a glide through the turn, braking beats in the flare */
      const ph = phase(t), glide = smooth((t - tTurn) / .3) * (1 - smooth((t - tLine) / .3)), amp = t < tOut ? 1 : .8;
      let w = mixWing(beat(ph % 1, amp), GLIDE, glide);
      if (flare > 0) { const fb = beat(((t - (TL - .95)) / .34) % 1, .55); w = mixWing(w, { flap: FLARE.flap + fb.flap * .8, fold: FLARE.fold + fb.fold * .4, wrist: FLARE.wrist + fb.wrist * .4, hand: FLARE.hand + fb.hand, sweep: FLARE.sweep, spread: FLARE.spread }, flare); }
      w = mixWing(w, PERCH_WING, fold);
      const legs = smooth((t - (TL - 1.1)) / .45), stand = smooth((t - (TL - .3)) / .35);
      const leg = [0, 1].map(i => mix(mix(TRAIL[i], REACH[i], legs), STAND[i], stand));
      const P = pose(w, { head: qSlerp(ID, HEAD_TURN, smooth((t - (TL - .7)) / .65)), tailSpread: mix(mix(.5, 1.5, flare), PERCH.tailSpread, fold),
        tailPitch: mix(mix(.03, .55, flare), PERCH.tailPitch, fold), leg, toes: mix(legs * .45, 1, stand), puff: fold });
      const bob = -Math.cos(2 * Math.PI * ph) * .05 * amp * k * (1 - Math.max(glide, flare));
      return { pos: add(r.p, mul(qRot(q, [0, 1, 0]), bob)), q, k, P };
    }
    return { at, T, ZC, behindFrom };
  }
  /* the flight out: from the perch, up and toward the camera, out at the top.  clearFrom: from then on the bird is
     clear above the emblem on the screen (the page keeps the emblem over it until then) */
  function flightOut(g) {
    const { W, H, k } = g, ZC = 2.2 * H, [px, py] = g.perch, U = span * k;
    const at3 = (sx, sy, f) => world(W, H, ZC, sx, sy, ZC * (1 - U / (f * H)));
    const P0 = world(W, H, ZC, px, py, 0), PERCH_Q = perchQ(norm(sub([W / 2, H / 2, ZC], P0))), seat = sub(P0, mul(qRot(PERCH_Q, ANCHOR), k));
    const A = at3(px - .2 * H, py - .22 * H, .4), B = at3(W * .5, .36 * H, .7), E = at3(W * .16, -.75 * H, 1.5);
    const pts = [[seat, 2], [seat, 2], [seat, 2.5], [vmix(seat, A, .5), 3], [A, 4], [B, 5], [E, 6], [sub(mul(E, 2), B), 6]];
    const R = route(pts.map(p => p[0]), pts.map(p => p[1]), U, { aLat: 26, g: 15, start: 5.5 });
    const T0 = .2, T = T0 + R.T;                             /* a crouch first */
    let clearFrom = T; for (let t = T0; t < T; t += .01) { const p = R.at(t - T0).p, sc = ZC / (ZC - p[2]); if ((p[1] - seat[1]) * sc > 1.3 * U * .5) { clearFrom = t; break; } }
    function at(t) {
      const r = R.at(Math.max(0, t - T0)), go = smooth((t - T0) / .55);
      const q = go > 0 ? qSlerp(PERCH_Q, heading(r.tan, mix(.5, .12, smooth((t - .5) / .8)), r.bank + mix(0, -.3, smooth((t - .6) / .8))), go) : PERCH_Q;
      const up = smooth(t / .26), fly = smooth((t - .22) / .12);
      const w = mixWing(mixWing(PERCH_WING, { flap: .95, fold: .12, wrist: .1, hand: .1, sweep: -.3, spread: 1.05 }, up), beat(((t - .26) / .37) % 1, 1.05), fly);
      const legs = smooth((t - .3) / .5), dip = Math.sin(Math.PI * clamp01(t / .34)) * -.07 * k;
      const P = pose(w, { head: qSlerp(HEAD_TURN, ID, smooth((t - .1) / .5)), toes: 1 - legs, leg: [0, 1].map(i => mix(STAND[i], TRAIL[i], legs)),
        tailSpread: mix(PERCH.tailSpread, .8, go), tailPitch: mix(PERCH.tailPitch, .1, go), puff: 1 - smooth(t / .3) });
      const bob = -Math.cos(2 * Math.PI * (t - .26) / .37) * .04 * k * smooth((t - .3) / .25);
      return { pos: add(add(r.p, [0, dip, 0]), mul(qRot(q, [0, 1, 0]), bob)), q, k, P };
    }
    return { at, T, ZC, clearFrom };
  }
  /* k for an emblem whose bird spans this many px across */
  const kFor = px => px * FIT / perchWidth;
  return { draw, flightIn, flightOut, kFor };
})();

/* Showing and hiding the emblem.  In: the rifles swing in and the ribbon unrolls at the perch while the eagle, in 3D
   on a canvas over the window (the sky), crosses close by from the left, turns behind the right edge, comes back
   further off and lands; the stars come once it sits.  Perched it is the flight's last frame, drawn once into a canvas
   of its own over the base (in window coordinates as the sky drew it: the same pixels, no jump), again on a resize.
   The guns are in front of the bird from its last big turn, far off at the left, until it is clear above them on
   its takeoff (the emblem over the sky then: the tail behind the guns, the feet on them); the switch is made where
   the bird is nowhere near the guns, so nothing of it passes through them.
   Out: the perched bird gives way to the sky's on the same pose, which takes off toward the viewer, and the rest
   falls, part by part.  With the flight in, a flag waves over most of the window in golden light and fades, and
   the bird screams as it first passes close by (the switch's click is what lets the page make a sound).  Reduced
   motion: no flights, no flag, no scream, the emblem just there or gone */
const FR = { anims: [], raf: 0, hideT: 0, sky: null, box: null, flag: null, flagRaf: 0, ac: null, voice: null, screamBuf: null, glow: 0 };
const FR_SPEED = 1.3;                    /* the flights' own times run this much faster */
const frQuiet = () => window.matchMedia("(prefers-reduced-motion: reduce)").matches;
function frStop(box) {
  FR.anims.forEach(a => a.cancel()); FR.anims = [];
  cancelAnimationFrame(FR.raf); FR.raf = 0; clearTimeout(FR.hideT);
  if (FR.sky) FR.sky.hidden = true;
  box.classList.remove("fr-over");
  cancelAnimationFrame(FR.flagRaf); FR.flagRaf = 0; FR.glow = 0; if (FR.flag) FR.flag.hidden = true;
  if (FR.voice) { FR.voice.out.gain.setTargetAtTime(0, FR.ac.currentTime, .05); FR.voice = null; }
}
function frSky() {
  let c = FR.sky;
  if (!c) { c = FR.sky = document.createElement("canvas"); c.className = "fr-sky"; c.setAttribute("aria-hidden", "true"); document.body.append(c); }
  const d = window.devicePixelRatio || 1;
  c.width = Math.round(innerWidth * d); c.height = Math.round(innerHeight * d); c.hidden = false;
  const x = c.getContext("2d"); x.setTransform(d, 0, 0, d, 0, 0);
  return x;
}
/* where the bird sits and how big it is, from the base's place in the window */
function frGeom(box) {
  const r = box.querySelector(".fr-base").getBoundingClientRect();
  return { W: innerWidth, H: innerHeight, perch: [r.left + r.width * FR_CX / FR_W, r.top + r.height * FR_CY / FR_H], k: E3.kFor(r.width * .9), r };
}
/* the perched bird: a canvas over the base with room around it for the raised wings */
function frPerch(box, show) {
  let c = box.querySelector(".fr-bird");
  if (!c) { c = document.createElement("canvas"); c.className = "fr-bird"; c.setAttribute("aria-hidden", "true"); box.prepend(c); }
  c.style.visibility = show ? "" : "hidden";
  if (!show) return;
  const g = frGeom(box), r = g.r, m = Math.round(r.width * .4), w = r.width + 2 * m, h = r.height + 2 * m, d = window.devicePixelRatio || 1;
  Object.assign(c.style, { left: -m + "px", top: -m + "px", width: w + "px", height: h + "px" });
  c.width = Math.round(w * d); c.height = Math.round(h * d);
  const x = c.getContext("2d"); x.setTransform(d, 0, 0, d, (m - r.left) * d, (m - r.top) * d);
  const f = E3.flightIn(g);
  E3.draw(x, g.W, g.H, f.ZC, f.at(f.T));
}
/* The flyby's scream: a red-tailed hawk's, the one films give their eagles (web/scream.mp3: Jonathon Jongsma's
   recording, xeno-canto XC71575, CC BY-SA 3.0; web/scream.mp3.txt).  Fetched with the page, decoded at the switch's
   click (the click is what lets a page make a sound), started as the bird's middle comes into the window, panned by
   its place across the window and louder the nearer it is */
const frScreamData = fetch("scream.mp3").then(r => r.ok ? r.arrayBuffer() : null).catch(() => null);
function frVoice(f, g) {
  const AC = window.AudioContext || window.webkitAudioContext;
  if (!AC) return null;
  try { FR.ac = FR.ac || new AC(); } catch (e) { return null; }
  const ac = FR.ac; if (ac.state === "suspended") ac.resume();
  let t = 0; for (; t < f.T * .4; t += .02) { const p = f.at(t).pos, sx = g.W / 2 + (p[0] - g.W / 2) * f.ZC / (f.ZC - p[2]); if (sx >= 0) break; }
  const at = ac.currentTime + t / FR_SPEED;
  const out = ac.createGain(), near = ac.createGain(), pan = ac.createStereoPanner ? ac.createStereoPanner() : null;
  out.gain.value = .8; near.connect(out); if (pan) { out.connect(pan); pan.connect(ac.destination); } else out.connect(ac.destination);
  const v = { out, near, pan };
  frScreamData.then(b => b && (FR.screamBuf || ac.decodeAudioData(b.slice(0)))).then(buf => {
    if (!buf || FR.voice !== v) return;
    FR.screamBuf = buf;
    const s = ac.createBufferSource(); s.buffer = buf; s.connect(near); s.start(Math.max(at, ac.currentTime));
  }).catch(() => {});
  return v;
}
function frVoiceAt(v, f, g, t) {
  if (!v) return;
  const p = f.at(t).pos, s = f.ZC / Math.max(1, f.ZC - p[2]), sx = g.W / 2 + (p[0] - g.W / 2) * s, now = FR.ac.currentTime;
  if (v.pan) v.pan.pan.setTargetAtTime(Math.max(-.85, Math.min(.85, (sx / g.W) * 2 - 1)), now, .05);
  v.near.gain.setTargetAtTime(Math.min(1, .4 + .45 * s), now, .05);
}

/* The flag: the Stars and Stripes as the law draws it (hoist 1, fly 1.9, the canton 7/13 by .76, 50 stars in rows
   of 6 and 5), in WebGL as cloth: a mesh the wind moves all over, the hoist too, turned away from the viewer and
   tilted, lit by a low golden sun from the left (diffuse, a silk sheen, a weave) through haze: parallel
   shafts, over the flag and the page alike.  Never more than half opaque: the page stays readable through
   it.  Under the sky, over the page; it fades in, waves, fades.  No WebGL: no flag */
const frEase = t => { t = Math.max(0, Math.min(1, t)); return t * t * (3 - 2 * t); };
const FR_FLAG = { inS: .9, holdS: 2.8, outS: 1.4, peak: .45 };
function frFlagCloth() {
  /* drawn at its own proportions, then squeezed into 2048 x 1024 for mipmaps; the mesh's UVs undo it */
  const h = 1078, w = 2048, c = document.createElement("canvas"); c.width = w; c.height = h;
  const x = c.getContext("2d"), st = h / 13, cw = .76 * h, ch = 7 * st;
  x.fillStyle = "#fff"; x.fillRect(0, 0, w, h); x.fillStyle = "#B22234";
  for (let i = 0; i < 13; i += 2) x.fillRect(0, i * st, w, st);
  x.fillStyle = "#3C3B6E"; x.fillRect(0, 0, cw, ch); x.fillStyle = "#fff";
  const star = (cx, cy, r) => { x.beginPath(); for (let i = 0; i < 10; i++) { const a = -Math.PI / 2 + i * Math.PI / 5, q = i % 2 ? r * .382 : r; x.lineTo(cx + q * Math.cos(a), cy + q * Math.sin(a)); } x.fill(); };
  for (let row = 0; row < 9; row++) for (let col = row % 2; col < 11; col += 2) star((col + 1) * .063 * h, (row + 1) * .054 * h, .0308 * h);
  const p = document.createElement("canvas"); p.width = 2048; p.height = 1024; p.getContext("2d").drawImage(c, 0, 0, 2048, 1024);
  return p;
}
const FR_SHAFTS = `
/* the sun's light through haze: parallel shafts (the sun is far: one direction everywhere, no source in sight),
   low in the west, from the left and a little down (17 degrees: golden light is a low sun's), bands of light and
   shade across them drifting slowly; a little brighter toward the left, where the shafts come in */
uniform vec2 res; uniform float tt;
float shafts(vec2 fc) {
  vec2 p = fc / res.y, dir = normalize(vec2(.96, -.29)), across = vec2(-dir.y, dir.x);
  float s = dot(p, across), a = dot(p, dir);
  float b = .5 + .5 * sin(s * 9. + tt * .18) * sin(s * 23. + 1.3 - tt * .11);
  b = pow(b, 1.7) * (.75 + .25 * sin(s * 41. + tt * .07));
  b *= .8 + .2 * sin(a * 2.2 + s * 3. + tt * .3);                                   /* the haze uneven along them */
  return b * (1.1 - .45 * clamp(a * .6, 0., 1.));
}`;
const FR_FLAG_VS = `
attribute vec2 a;
uniform float t; uniform mat3 R; uniform vec3 O; uniform vec2 F;
varying vec2 uv; varying vec3 n; varying vec3 q;
vec3 P(vec2 p) {
  float u = p.x, v = p.y;
  /* waves running from the hoist out, growing toward the fly but never still; a slower swell; the hoist's own sway */
  float z = .11 * (.4 + .6 * u) * sin(6.4 * u - 4.6 * t + 1.1 * v + .7 * sin(1.3 * t))
          + .036 * sin(12.5 * u + 2.6 * v - 7.2 * t)
          + .03 * sin(3.4 * v + 1.6 * u - 2.1 * t)
          + .05 * sin(1.1 * t + 1.7 * v) * (1. - u);
  float y = (.5 - v) - .05 * u * u + .018 * sin(5. * u - 3.7 * t + 2. * v);
  float x = (u - .5) * 1.9 - .03 * u * (1. + sin(3.1 * t + 4. * u));
  return vec3(x, y, z);
}
void main() {
  vec3 p = P(a), du = P(a + vec2(.002, 0.)) - p, dv = P(a + vec2(0., .002)) - p;
  n = R * normalize(cross(dv, du));
  q = R * p + O;
  uv = a;
  float nr = .1, fr = 50.;
  gl_Position = vec4(q.x * F.x, q.y * F.y, q.z * (fr + nr) / (nr - fr) + 2. * fr * nr / (nr - fr), -q.z);
}`;
const FR_FLAG_FS = `
precision mediump float;
` + FR_SHAFTS + `
uniform sampler2D tex;
varying vec2 uv; varying vec3 n; varying vec3 q;
void main() {
  vec3 N = normalize(n), V = normalize(-q);
  if (dot(N, V) < 0.) N = -N;
  vec3 L = normalize(vec3(-.82, .22, .53)), H = normalize(L + V), sun = vec3(1., .76, .42);
  vec3 base = pow(texture2D(tex, uv).rgb, vec3(2.2));
  float dif = max(dot(N, L), 0.), sp = pow(max(dot(N, H), 0.), 36.), rim = pow(1. - max(dot(N, V), 0.), 3.);
  float weave = .93 + .07 * sin(uv.x * 1400.) * sin(uv.y * 740.);
  float fall = .75 + .8 * shafts(gl_FragCoord.xy);                                 /* in a shaft or between */
  vec3 c = base * weave * (vec3(.07, .05, .035) + sun * 2.3 * dif * fall) + sun * (.45 * sp + .2 * rim * dif) * fall;
  c = c / (c + vec3(.55)) * 1.4;                                                    /* film's shoulder */
  c = pow(c, vec3(1. / 2.2));
  c *= vec3(1.06, .98, .82);                                                        /* graded warm */
  gl_FragColor = vec4(c, 1.);
}`;
const FR_HAZE_VS = `attribute vec2 a; void main() { gl_Position = vec4(a, 0., 1.); }`;
const FR_HAZE_FS = `
precision mediump float;
` + FR_SHAFTS + `
void main() {
  float i = shafts(gl_FragCoord.xy) * .6;
  gl_FragColor = vec4(vec3(1., .76, .4) * i, i * .3);                             /* premultiplied: light over what is under */
}`;
function frFlagGL(c) {
  const gl = c.getContext("webgl", { premultipliedAlpha: true, antialias: true, alpha: true });
  if (!gl) return null;
  const prog = (vs, fs) => { const p = gl.createProgram();
    for (const [ty, src] of [[gl.VERTEX_SHADER, vs], [gl.FRAGMENT_SHADER, fs]]) { const s = gl.createShader(ty); gl.shaderSource(s, src); gl.compileShader(s);
      if (!gl.getShaderParameter(s, gl.COMPILE_STATUS)) throw new Error(gl.getShaderInfoLog(s)); gl.attachShader(p, s); }
    gl.linkProgram(p); if (!gl.getProgramParameter(p, gl.LINK_STATUS)) throw new Error(gl.getProgramInfoLog(p)); return p; };
  const flag = prog(FR_FLAG_VS, FR_FLAG_FS), haze = prog(FR_HAZE_VS, FR_HAZE_FS);
  /* the cloth's mesh: 120 x 64 quads */
  const NU = 120, NV = 64, vtx = new Float32Array((NU + 1) * (NV + 1) * 2), idx = new Uint16Array(NU * NV * 6);
  for (let j = 0, k = 0; j <= NV; j++) for (let i = 0; i <= NU; i++) { vtx[k++] = i / NU; vtx[k++] = j / NV; }
  for (let j = 0, k = 0; j < NV; j++) for (let i = 0; i < NU; i++) { const o = j * (NU + 1) + i; idx.set([o, o + 1, o + NU + 1, o + 1, o + NU + 2, o + NU + 1], k); k += 6; }
  const vb = gl.createBuffer(); gl.bindBuffer(gl.ARRAY_BUFFER, vb); gl.bufferData(gl.ARRAY_BUFFER, vtx, gl.STATIC_DRAW);
  const ib = gl.createBuffer(); gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER, ib); gl.bufferData(gl.ELEMENT_ARRAY_BUFFER, idx, gl.STATIC_DRAW);
  const qb = gl.createBuffer(); gl.bindBuffer(gl.ARRAY_BUFFER, qb); gl.bufferData(gl.ARRAY_BUFFER, new Float32Array([-1, -1, 3, -1, -1, 3]), gl.STATIC_DRAW);
  const tex = gl.createTexture(); gl.bindTexture(gl.TEXTURE_2D, tex);
  gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, gl.RGBA, gl.UNSIGNED_BYTE, frFlagCloth()); gl.generateMipmap(gl.TEXTURE_2D);
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR_MIPMAP_LINEAR); gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.LINEAR);
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE); gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
  const U = (p, n) => gl.getUniformLocation(p, n);
  return { gl, flag, haze, vb, ib, qb, tex, n: idx.length, fa: gl.getAttribLocation(flag, "a"), ha: gl.getAttribLocation(haze, "a"),
    u: { t: U(flag, "t"), R: U(flag, "R"), O: U(flag, "O"), F: U(flag, "F"), tex: U(flag, "tex"), res: U(haze, "res"), ht: U(haze, "tt"), fres: U(flag, "res"), ft: U(flag, "tt") } };
}
/* the flag's turn (yaw: the fly end away), tilt (roll) and pitch at time t: a slow drift, as a camera on a crane */
function frFlagPose(t) {
  const yaw = .42 + .05 * Math.sin(.5 * t), roll = -.11 + .02 * Math.sin(.37 * t), pitch = .1;
  const cy = Math.cos(yaw), sy = Math.sin(yaw), cr = Math.cos(roll), sr = Math.sin(roll), cp = Math.cos(pitch), sp = Math.sin(pitch);
  /* R = Rz(roll) * Rx(pitch) * Ry(yaw), column-major for WebGL */
  const Ry = [cy, 0, -sy, 0, 1, 0, sy, 0, cy], Rx = [1, 0, 0, 0, cp, sp, 0, -sp, cp], Rz = [cr, sr, 0, -sr, cr, 0, 0, 0, 1];
  const mm = (A, B) => { const C = new Array(9); for (let c = 0; c < 3; c++) for (let r = 0; r < 3; r++) C[c * 3 + r] = A[r] * B[c * 3] + A[3 + r] * B[c * 3 + 1] + A[6 + r] * B[c * 3 + 2]; return C; };
  return mm(Rz, mm(Rx, Ry));
}
/* how far off and where, for the flag to fill all but the window's margin (its corners and the waves' room) */
function frFlagFit(R, F) {
  const corners = [[-.95, .5], [.95, .5], [-.95, -.55], [.95, -.55]].flatMap(([x, y]) => [[x, y, .14], [x, y, -.14]]);
  let D = 3, ox = 0, oy = 0;
  for (let it = 0; it < 12; it++) {
    let x0 = 1e9, x1 = -1e9, y0 = 1e9, y1 = -1e9;
    for (const [x, y, z] of corners) { const qx = R[0] * x + R[3] * y + R[6] * z + ox, qy = R[1] * x + R[4] * y + R[7] * z + oy, qz = R[2] * x + R[5] * y + R[8] * z - D;
      const sx = qx * F[0] / -qz, sy = qy * F[1] / -qz; x0 = Math.min(x0, sx); x1 = Math.max(x1, sx); y0 = Math.min(y0, sy); y1 = Math.max(y1, sy); }
    const grow = Math.max((x1 - x0) / 1.9, (y1 - y0) / 1.75);
    D *= grow; ox -= (x0 + x1) / 2 * D / F[0] * .9; oy -= (y0 + y1) / 2 * D / F[1] * .9;
  }
  return [ox, oy, -D];
}
function frFlag() {
  if (frQuiet()) return;
  let c = FR.flag;
  if (!c) { c = FR.flag = document.createElement("canvas"); c.className = "fr-flag"; c.setAttribute("aria-hidden", "true"); document.body.append(c); }
  if (FR.glFlag === undefined) { try { FR.glFlag = frFlagGL(c); } catch (e) { FR.glFlag = null; } }
  const G = FR.glFlag; if (!G) return;
  const gl = G.gl, d = Math.min(2, window.devicePixelRatio || 1), W = innerWidth, H = innerHeight;
  c.width = Math.round(W * d); c.height = Math.round(H * d); c.hidden = false; c.style.opacity = 0;
  const f = 1 / Math.tan(17 * Math.PI / 180), Fm = [f * H / W, f];
  const F = FR_FLAG, T = F.inS + F.holdS + F.outS, t0 = performance.now();
  const step = now => {
    const t = (now - t0) / 1000;
    if (t >= T || gl.isContextLost()) { FR.flagRaf = 0; FR.glow = 0; c.hidden = true; return; }
    FR.glow = Math.min(1, frEase(t / F.inS), frEase((T - t) / F.outS));
    c.style.opacity = F.peak * FR.glow;
    const R = frFlagPose(t), O = frFlagFit(R, Fm);
    O[2] *= 1 - .05 * t / T;                               /* a slow push in */
    gl.viewport(0, 0, c.width, c.height); gl.clearColor(0, 0, 0, 0); gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT);
    gl.enable(gl.DEPTH_TEST); gl.disable(gl.BLEND);
    gl.useProgram(G.flag); gl.bindBuffer(gl.ARRAY_BUFFER, G.vb); gl.enableVertexAttribArray(G.fa); gl.vertexAttribPointer(G.fa, 2, gl.FLOAT, false, 0, 0);
    gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER, G.ib); gl.activeTexture(gl.TEXTURE0); gl.bindTexture(gl.TEXTURE_2D, G.tex);
    gl.uniform1i(G.u.tex, 0); gl.uniform1f(G.u.t, t); gl.uniformMatrix3fv(G.u.R, false, R); gl.uniform3fv(G.u.O, O); gl.uniform2fv(G.u.F, Fm);
    gl.uniform2f(G.u.fres, c.width, c.height); gl.uniform1f(G.u.ft, t);
    gl.drawElements(gl.TRIANGLES, G.n, gl.UNSIGNED_SHORT, 0);
    gl.disable(gl.DEPTH_TEST); gl.enable(gl.BLEND); gl.blendFunc(gl.ONE, gl.ONE_MINUS_SRC_ALPHA);
    gl.useProgram(G.haze); gl.bindBuffer(gl.ARRAY_BUFFER, G.qb); gl.enableVertexAttribArray(G.ha); gl.vertexAttribPointer(G.ha, 2, gl.FLOAT, false, 0, 0);
    gl.uniform2f(G.u.res, c.width, c.height); gl.uniform1f(G.u.ht, t);
    gl.drawArrays(gl.TRIANGLES, 0, 3);
    FR.flagRaf = requestAnimationFrame(step);
  };
  FR.flagRaf = requestAnimationFrame(step);
}

/* the bird in the flag's light while it shows: gold laid over its own pixels only (source-atop), stronger on the
   side the low sun comes from, as much as the flag shows */
function frGild(x, g) {
  const gr = x.createLinearGradient(0, 0, g.W * .96, g.W * .29);
  gr.addColorStop(0, `rgba(255,190,90,${(.42 * FR.glow).toFixed(3)})`); gr.addColorStop(1, `rgba(200,120,40,${(.22 * FR.glow).toFixed(3)})`);
  x.save(); x.globalCompositeOperation = "source-atop"; x.fillStyle = gr; x.fillRect(0, 0, g.W, g.H); x.restore();
}
/* run a flight on the sky, done() in the frame it ends; the emblem over the sky while behind(t); voice: the scream's
   nodes, kept on the bird */
function frFly(box, f, g, behind, done, voice) {
  const x = frSky(), t0 = performance.now();
  const step = now => {
    const t = (now - t0) / 1000 * FR_SPEED;
    frVoiceAt(voice, f, g, Math.min(t, f.T));
    if (t >= f.T) { FR.raf = 0; done(); FR.sky.hidden = true; box.classList.remove("fr-over"); return; }
    box.classList.toggle("fr-over", behind(t));
    x.clearRect(0, 0, g.W, g.H);
    E3.draw(x, g.W, g.H, f.ZC, f.at(t));
    if (FR.glow > 0) frGild(x, g);
    FR.raf = requestAnimationFrame(step);
  };
  FR.raf = requestAnimationFrame(step);
}
function frShow(box, animate) {
  frStop(box);
  FR.box = box;
  if (!box.querySelector(".fr-base")) box.innerHTML = freedomBase();
  box.hidden = false;
  if (!animate || frQuiet()) return frPerch(box, true);
  frPerch(box, false);
  const g = frGeom(box), f = E3.flightIn(g), T = f.T / FR_SPEED * 1000, q = s => box.querySelector(s);
  frFlag();
  FR.voice = frVoice(f, g);
  frFly(box, f, g, t => t >= f.behindFrom, () => frPerch(box, true), FR.voice);   /* the flight says when: deep in its last turn */
  /* the perch first: rifles swing in, the ribbon unrolls; the stars once the eagle sits */
  FR.anims.push(q(".fr-rifle1").animate([{ transform: "translate(-30px,20px) rotate(-30deg)", opacity: 0 }, { transform: "none", opacity: 1 }], { duration: 700, delay: 200, easing: "cubic-bezier(.2,.8,.3,1)", fill: "backwards" }));
  FR.anims.push(q(".fr-rifle2").animate([{ transform: "translate(30px,20px) rotate(30deg)", opacity: 0 }, { transform: "none", opacity: 1 }], { duration: 700, delay: 350, easing: "cubic-bezier(.2,.8,.3,1)", fill: "backwards" }));
  FR.anims.push(q(".fr-ribbon").animate([{ transform: "scale(0,1)", opacity: 0 }, { transform: "scale(1.06,1)", opacity: 1, offset: .8 }, { transform: "none", opacity: 1 }], { duration: 800, delay: 600, easing: "ease-out", fill: "backwards" }));
  FR.anims.push(q(".fr-stars").animate([{ transform: "scale(0)", opacity: 0 }, { transform: "scale(1.15)", opacity: 1, offset: .7 }, { transform: "none", opacity: 1 }], { duration: 700, delay: T, easing: "ease-out", fill: "backwards" }));
}
function frHide(box) {
  if (box.hidden) return;
  frStop(box);
  FR.box = null;
  if (frQuiet()) { box.hidden = true; return; }
  const g = frGeom(box), f = E3.flightOut(g), q = s => box.querySelector(s);
  frFly(box, f, g, t => t < f.clearFrom, () => {});            /* until clear above the guns */
  frPerch(box, false);                   /* the sky has it now, on the same pose */
  /* the rest falls, each part on its own: the drop in the drawing's units, past the window's bottom */
  const drop = (g.H - g.r.top + 40) * FR_W / g.r.width;
  let end = f.T / FR_SPEED * 1000;
  [[".fr-stars", 250, -12], [".fr-rifle1", 450, -38], [".fr-rifle2", 620, 31], [".fr-ribbon", 820, 12]].forEach(([s, delay, turn]) => {
    const duration = 900 + Math.abs(turn) * 6;
    end = Math.max(end, delay + duration);
    FR.anims.push(q(s).animate([{ transform: "none" }, { transform: `translate(${turn * .4}px,${drop.toFixed(0)}px) rotate(${turn}deg)` }],
      { duration, delay, easing: "cubic-bezier(.55,0,1,.45)", fill: "forwards" }));
  });
  FR.hideT = setTimeout(() => { frStop(box); box.hidden = true; }, end + 50);
}
/* a new window size moves the corner: the perched bird drawn again for it (not while it flies) */
let frResizeT = 0;
window.addEventListener("resize", () => { clearTimeout(frResizeT); frResizeT = setTimeout(() => { if (FR.box && !FR.raf && !FR.box.hidden) frPerch(FR.box, true); }, 100); });
