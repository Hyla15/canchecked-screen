// What gauge_plate.js (the designs with one value) and gauge_parts.js (with more) draw a plate with,
// the same as lib/dashcore/src/dashcore/plate_pen.h. Every number is in the units of
// docs/gauge-designs.svg, where a plate has a radius of 78 and a rim of 2 around that.

export const PLATE_EDGE = 79;  // the outside of the rim, which is the radius of the geometry
export const BAND_SCALE = { thin: 0.65, normal: 1, thick: 1.4 };

// Where block `i` of `count` lies on the scale; each fills `share` of its room.
export function blockPlace(count, share, i) {
  const pitch = 1 / (count - (1 - share));  // the last one ends where the scale does
  return [pitch * i, Math.min(1, pitch * (i + share))];
}

// Draws into `out`, around the middle of the plate or another one (moveTo()).
export function pen(g, out) {
  const unit = g.r / PLATE_EDGE;
  let atX = 0;
  let atY = 0;
  const x = (units) => g.cx + (atX + units) * unit;
  const y = (units) => g.cy + (atY + units) * unit;
  const point = (angle, radius) => {
    const a = (angle * Math.PI) / 180;
    return { x: x(radius * Math.cos(a)), y: y(radius * Math.sin(a)) };
  };
  const arc = (outer, inner, innerEnd, a0, a1, color, more = {}) => out.push({
    k: 'arc', x: x(0), y: y(0), r0: outer * unit, r1: inner * unit, r2: innerEnd * unit, a0, a1, color, ...more,
  });
  const disc = (r, color, more = {}) => out.push({ k: 'disc', x: x(0), y: y(0), r: r * unit, color, ...more });
  // From (x0, y0) to (x1, y1), in pixels; half as wide as `w0` and `w1`, in units.
  const line = (x0, y0, x1, y1, w0, w1, color, more = {}) => out.push({
    k: 'line', flat: true, x0, y0, x1, y1, t0: w0 * unit, t1: w1 * unit, color, ...more,
  });
  return {
    x,
    y,
    arc,
    disc,
    line,
    moveTo(toX, toY) {
      atX = toX;
      atY = toY;
    },
    // The plate with its rim, as far as it has them.
    plate(c) {
      if (c.face) disc(c.rim ? 78 : PLATE_EDGE, c.face, { veil: 'face' });
      if (c.rim) arc(PLATE_EDGE, 77, 77, 0, 360, c.rim);
    },
    // What of a disc lies between two heights.
    slice: (r, top, bottom, color) => disc(r, color, { cut: true, y0: y(top), y1: y(bottom) }),
    // A line along the radius at angle `a`.
    spoke(a, from, to, w0, w1, color, more) {
      const p = point(a, from);
      const q = point(a, to);
      line(p.x, p.y, q.x, q.y, w0, w1, color, more);
    },
    // An upright bar, `half` as wide on both sides of `at`.
    bar: (at, top, bottom, half, color, more) => line(x(at), y(bottom), x(at), y(top), half, half, color, more),
    number(a, r, size, text, color) {
      const p = point(a, r);
      out.push({ k: 'text', x: p.x, y: p.y, size: size * unit, text, color, font: 'sans' });
    },
  };
}

// The last zone that has `f` in it, or null.
export function zoneAt(zones, f) {
  let hit = null;
  for (const z of zones) if (f >= z.from && f <= z.to) hit = z;
  return hit;
}

// A filled stretch of the scale in pieces [from, to, zone], cut where a zone begins or ends.
export function zonePieces(zones, from, to) {
  const cuts = [from, to];
  for (const z of zones) for (const x of [z.from, z.to]) if (x > from && x < to) cuts.push(x);
  cuts.sort((p, q) => p - q);
  const out = [];
  for (let i = 0; i + 1 < cuts.length; i++) {
    if (cuts[i + 1] - cuts[i] < 1e-6) continue;
    out.push([cuts[i], cuts[i + 1], zoneAt(zones, (cuts[i] + cuts[i + 1]) / 2)]);
  }
  return out;
}
