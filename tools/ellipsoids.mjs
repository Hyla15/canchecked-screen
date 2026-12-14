// Ray casting of animals built from ellipsoids, for tools/make_boot_animals.mjs (the startup
// screen) and tools/make_critters.mjs (the animals of the page backgrounds).

// The nearest of `parts` ({ c: centre, r: radii }) that the ray from `o` along `dir` hits:
// { part, t, p (the point), n (the unit normal there) }, or null.
export function castRay(parts, o, dir) {
  let best = Infinity;
  let hit = null;
  for (const part of parts) {
    const oc = [0, 1, 2].map((k) => (o[k] - part.c[k]) / part.r[k]);
    const dd = [0, 1, 2].map((k) => dir[k] / part.r[k]);
    const a = dd[0] * dd[0] + dd[1] * dd[1] + dd[2] * dd[2];
    const b = 2 * (oc[0] * dd[0] + oc[1] * dd[1] + oc[2] * dd[2]);
    const c = oc[0] * oc[0] + oc[1] * oc[1] + oc[2] * oc[2] - 1;
    const disc = b * b - 4 * a * c;
    if (disc < 0) continue;
    const t = (-b - Math.sqrt(disc)) / (2 * a);
    if (t > 0 && t < best) {
      best = t;
      hit = part;
    }
  }
  if (!hit) return null;
  const p = [0, 1, 2].map((k) => o[k] + dir[k] * best);
  const n = [0, 1, 2].map((k) => (p[k] - hit.c[k]) / (hit.r[k] * hit.r[k]));
  const nl = Math.hypot(...n);
  return { part: hit, t: best, p, n: n.map((x) => x / nl) };
}

// A frame of n x n `color`s ([r, g, b], or null: nothing) with an outline: `edge` round the
// figure, and the colour times `dim` where a part nearer by more than `step` (`depth`, the ray's
// t) lies beside it. Empty pixels stay null.
export function outline(color, depth, n, { edge, step, dim }) {
  const out = color.slice();
  for (let j = 0; j < n; j++) {
    for (let i = 0; i < n; i++) {
      const k = j * n + i;
      const around = [[i - 1, j], [i + 1, j], [i, j - 1], [i, j + 1]]
        .filter(([x, y]) => x >= 0 && y >= 0 && x < n && y < n).map(([x, y]) => y * n + x);
      if (!color[k]) {
        if (around.some((m) => color[m])) out[k] = edge;
      } else if (around.some((m) => color[m] && depth[m] < depth[k] - step)) {
        out[k] = color[k].map((x) => Math.round(x * dim));
      }
    }
  }
  return out;
}
