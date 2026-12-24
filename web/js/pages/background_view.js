// The background of a page in the previews (Display tab and the editor), drawn as the screen
// draws it: the colour, the picture or GIF (darkened), the vine and the animal walking over it.
// A canvas that sits behind the preview's SVG; it moves on its own (GIF frames, the animal at
// 10 steps a second) while it is on the page.

import { download } from '../api.js';
import { decodeAnimation, rgbFrom565 } from '../model/boot_anim.js';
import { baseColor, normalizeBackground, usesFile } from '../model/background.js';
import { spriteBox } from '../model/critter_frames.js';
import {
  TICK_MS, createCritter, critterDecor, critterSprites, setOccupied, startJoke, stepCritter,
} from '../model/critters.js';
import { h } from '../ui.js';

const sheets = new Map();  // animal -> promise of { frames: [canvas], boxes }
let carPreview = null;     // carMood() to try in the previews, or null
// A background file as the previews use it: { width, height, frameMs, count, frame(i) -> canvas }.
const files = new Map();   // "<id>@<version>" -> { promise of all of it, users, stop }, while it comes
const wholes = new Map();  // "<id>@<version>" -> all of it, once it is there
const firsts = new Map();  // "<id>@<version>" -> promise of its first frame only (count 1)
const pendingFirsts = new Set();

function canvasOf(w, h, fill) {
  const c = document.createElement('canvas');
  c.width = w;
  c.height = h;
  const ctx = c.getContext('2d');
  const img = ctx.createImageData(w, h);
  fill(img);
  ctx.putImageData(img, 0, 0);
  return c;
}

// One frame (RGB565 pixels) as a canvas; `transparentBlack`: colour 0 is see-through.
export const frameCanvas = (px, w, h, transparentBlack = false) => canvasOf(w, h, (img) => {
  for (let i = 0; i < px.length; i++) {
    const v = px[i];
    if (transparentBlack && !v) continue;
    const [r, g, b] = rgbFrom565(v);
    img.data.set([r, g, b, 255], i * 4);
  }
});

// Up to 2 MB, which takes a while on a weak Wi-Fi.
const fetchBytes = (url, signal = null) => download(url, { timeout: 120000, signal });

export function loadCritterSheet(animal) {
  return cached(sheets, animal, () => fetchBytes(`/api/critters/${animal}`).then((bytes) => {
    const anim = decodeAnimation(bytes);
    const frames = [];
    const boxes = [];
    for (let i = 0; i < anim.frameCount; i++) {
      const px = anim.frame(i);
      boxes.push(spriteBox(px));
      frames.push(frameCanvas(px, anim.width, anim.height, true));
    }
    return { frames, boxes };
  }));
}

// The canvases that are kept to draw a frame again, of all files together, the oldest first. A full screen takes 0.9 MB, and a
// GIF can have 255 of those: a phone has no room for all of them.
const KEPT_BYTES = 32 * 1024 * 1024;
const kept = [];
let keptBytes = 0;

function keep(canvases, i, canvas) {
  const bytes = canvas.width * canvas.height * 4;
  canvases.set(i, canvas);
  kept.push({ canvases, i, bytes });
  keptBytes += bytes;
  while (keptBytes > KEPT_BYTES && kept.length > 1) {
    const old = kept.shift();
    keptBytes -= old.bytes;
    const gone = old.canvases.get(old.i);
    old.canvases.delete(old.i);
    gone.width = gone.height = 0;  // a browser can take a while to see that nobody uses it
  }
}

// A file's frames become canvases when they are first drawn: a GIF of 50 frames would keep the
// page busy for a while before its first one shows. `frame(i)` is to be drawn at once: it is not kept for ever.
export function pictureOf(bytes) {
  const anim = decodeAnimation(bytes);
  const canvases = new Map();
  return {
    width: anim.width, height: anim.height, frameMs: anim.frameMs, count: anim.frameCount,
    frame(i) {
      if (!canvases.has(i)) keep(canvases, i, canvasOf(anim.width, anim.height, (img) => img.data.set(anim.rgba(i))));
      return canvases.get(i);
    },
  };
}

function cached(map, key, load) {
  if (!map.has(key)) {
    map.set(key, load().catch((e) => {
      map.delete(key);
      throw e;
    }));
  }
  return map.get(key);
}

// The first frame of a background file, for the small previews and to show at once: the dashboard
// sends only that (?first=1), a fraction of a GIF. Never the whole file while that is still on its
// way: behind its megabytes the small previews stayed black. `version` changes when a file is
// uploaded again, so the previews fetch the new one.
export function loadFirstFrame(id, version = 0) {
  const key = `${id}@${version}`;
  if (wholes.has(key)) return Promise.resolve(wholes.get(key));
  return cached(firsts, key, () => {
    const p = fetchBytes(`/api/background/${id}?first=1`).then(pictureOf);
    pendingFirsts.add(p);
    p.finally(() => pendingFirsts.delete(p)).catch(() => {});
    return p;
  });
}

let wholeFilesAfter = Promise.resolve();

// Whole files wait for `promise` too: the list of the files on the dashboard, after which the
// small previews ask for their first frames.
export function holdWholeFiles(promise) {
  wholeFilesAfter = Promise.allSettled([wholeFilesAfter, promise]);
}

// All of a background file, for a preview that moves. The dashboard sends one file at a time, so
// it is asked for once the first frames have come (and the list they wait for, holdWholeFiles):
// the small previews do not wait for megabytes. `signal`: the caller no longer needs it. Once no
// caller does, a file that is still coming is stopped, so the dashboard is free for the next one;
// without a signal it is always needed.
export function loadBackgroundFile(id, version = 0, signal = null) {
  const key = `${id}@${version}`;
  if (wholes.has(key)) return Promise.resolve(wholes.get(key));
  let f = files.get(key);
  if (!f) {
    const stop = new AbortController();
    f = { users: 0, stop };
    f.promise = new Promise((r) => setTimeout(r, 0))
      .then(() => wholeFilesAfter)
      .then(() => Promise.allSettled([...pendingFirsts]))
      .then(() => {
        if (stop.signal.aborted) throw new Error('No longer needed.');
        return fetchBytes(`/api/background/${id}`, stop.signal);
      })
      .then(pictureOf)
      .then((p) => {
        if (files.get(key) === f) wholes.set(key, p);
        return p;
      })
      .finally(() => {
        if (files.get(key) === f) files.delete(key);
      });
    files.set(key, f);
  }
  if (!signal) {
    f.users = Infinity;
  } else if (!signal.aborted) {
    f.users++;
    signal.addEventListener('abort', () => {
      if (--f.users > 0 || files.get(key) !== f) return;
      files.delete(key);
      f.stop.abort();
    }, { once: true });
  }
  return f.promise;
}

// For a page that changed its picture: forget the old one.
export function forgetBackgroundFile(id) {
  for (const map of [files, wholes, firsts]) {
    for (const key of [...map.keys()]) if (key.startsWith(`${id}@`)) map.delete(key);
  }
}

const VINE_RGB = new Map();
function css565(c) {
  if (!VINE_RGB.has(c)) {
    const [r, g, b] = rgbFrom565(c);
    VINE_RGB.set(c, `rgb(${r},${g},${b})`);
  }
  return VINE_RGB.get(c);
}

export function createBackgroundView() {
  const canvas = h('canvas', { class: 'screen-bg', 'aria-hidden': 'true' });
  const ctx = canvas.getContext('2d');
  let spec = null;      // { screen, background, theme, occupied, version }
  let picture = null;   // the loaded file, or null
  let sheet = null;     // the animal's frames
  let critter = null;
  let critterKey = '';
  let timer = 0;
  let started = 0;
  let loading = '';
  let whole = null;     // stops the whole file that is coming for this view
  let watch = 0;

  function key(s) {
    const b = normalizeBackground(s.background);
    return `${b.animal}|${b.animalSize}|${s.screen.w}x${s.screen.h}${s.screen.round ? 'r' : ''}`;
  }

  // spec: { screen: { w, h, round }, background (the page's), theme, occupied: [{ x, y, w, h }]
  // in screen pixels, version: of the background file }.
  function set(next) {
    spec = next;
    const b = normalizeBackground(spec.background);
    if (canvas.width !== spec.screen.w || canvas.height !== spec.screen.h) {
      canvas.width = spec.screen.w;
      canvas.height = spec.screen.h;
    }
    canvas.classList.toggle('round', !!spec.screen.round);
    const k = key(spec);
    if (k !== critterKey) {
      critterKey = k;
      critter = null;
      sheet = null;
      if (b.animal) {
        const animal = b.animal;
        loadCritterSheet(animal).then((s) => {
          if (critterKey !== k) return;
          sheet = s;
          critter = createCritter({
            animal, screen: spec.screen, occupied: spec.occupied || [], seed: (Date.now() & 0x7fffffff) || 1, boxes: s.boxes,
            size: b.animalSize,
          });
          draw();
          run();
        }).catch(() => {});
      }
    } else if (critter) {
      setOccupied(critter, spec.occupied || []);
    }
    const fileKey = usesFile(b) ? `${b.file}@${spec.version || 0}` : '';
    if (fileKey !== loading) {
      stopWhole();
      loading = fileKey;
      picture = null;
      if (fileKey) {
        // Its first frame at once, then all of it to move.
        const show = (p) => {
          if (loading !== fileKey || (picture && picture.count >= p.count)) return;
          picture = p;
          started = performance.now();
          draw();
          run();
        };
        loadFirstFrame(b.file, spec.version || 0).then(show).catch(() => {});
        const stop = new AbortController();
        whole = stop;
        loadBackgroundFile(b.file, spec.version || 0, stop.signal).then(show).catch(() => {}).finally(() => {
          if (whole === stop) stopWhole();
        });
        // A preview taken off the page (another page chosen, another tab) needs it no longer.
        watch = setInterval(() => {
          if (!canvas.isConnected) {
            stopWhole();
            loading = '';
          }
        }, 500);
      }
    }
    draw();
    run();
  }

  function stopWhole() {
    clearInterval(watch);
    watch = 0;
    if (whole) whole.abort();
    whole = null;
  }

  function animated() {
    return !!critter || (picture && picture.count > 1);
  }

  function run() {
    if (timer || !animated()) return;
    timer = setInterval(() => {
      if (!canvas.isConnected) {
        clearInterval(timer);
        timer = 0;
        return;
      }
      if (canvas.offsetParent === null) return;  // in a closed part of the page
      if (critter) stepCritter(critter, carPreview);
      draw();
    }, TICK_MS);
  }

  function draw() {
    if (!spec) return;
    const { w, h: hgt } = spec.screen;
    const b = normalizeBackground(spec.background);
    ctx.imageSmoothingEnabled = false;
    ctx.fillStyle = baseColor(spec.theme);
    ctx.fillRect(0, 0, w, hgt);
    if (picture && usesFile(b)) {
      const n = picture.count;
      const i = n > 1 ? Math.floor((performance.now() - started) / picture.frameMs) % n : 0;
      const k = Math.max(1, Math.floor(Math.min(w / picture.width, hgt / picture.height)));
      const pw = picture.width * k;
      const ph = picture.height * k;
      ctx.drawImage(picture.frame(i), Math.floor((w - pw) / 2), Math.floor((hgt - ph) / 2), pw, ph);
      if (b.darken) {
        ctx.fillStyle = `rgba(0,0,0,${b.darken / 100})`;
        ctx.fillRect(0, 0, w, hgt);
      }
    }
    if (critter && sheet) {
      for (const d of critterDecor(critter)) {
        ctx.fillStyle = css565(d.color);
        ctx.beginPath();
        ctx.arc(d.x, d.y, d.r, 0, Math.PI * 2);
        ctx.fill();
      }
      for (const s of critterSprites(critter)) {
        const img = sheet.frames[s.frame];
        if (!img) continue;
        ctx.save();
        ctx.translate(s.x, s.y);
        if (s.angle) ctx.rotate((s.angle * Math.PI) / 180);
        ctx.scale(s.flip ? -s.scale : s.scale, s.scale);
        ctx.drawImage(img, -s.ax, -s.ay);
        ctx.restore();
      }
    }
  }

  return {
    el: canvas, set, draw,
    // The animal does joke `name` now (critters.js startJoke), to see it without waiting.
    joke(name) {
      try {
        if (critter) startJoke(critter, name);
      } catch {
        // another animal's joke
      }
    },
  };
}

// The animals in the previews react to `mood` (carMood(); null: back to the calm life), to see
// what they do without driving.
export function previewCar(mood) {
  carPreview = mood || null;
}
