// The background of a page in the previews (Display tab and the editor), drawn as the screen
// draws it: the colour, the picture or GIF (darkened), the vine and the animal walking over it.
// A canvas that sits behind the preview's SVG; it moves on its own (GIF frames, the animal at
// 10 steps a second) while it is on the page.

import { decodeAnimation, rgbFrom565 } from '../model/boot_anim.js';
import { baseColor, normalizeBackground, usesFile } from '../model/background.js';
import { SPRITE } from '../model/critter_frames.js';
import {
  TICK_MS, createCritter, critterDecor, critterSprites, setOccupied, startJoke, stepCritter,
} from '../model/critters.js';
import { h } from '../ui.js';

const sheets = new Map();  // animal -> promise of { frames: [canvas], boxes }
let carPreview = null;     // carMood() to try in the previews, or null
const files = new Map();   // "<id>@<version>" -> promise of { width, height, frameMs, frames: [canvas] }

function toCanvas(px, w, h, transparentBlack) {
  const c = document.createElement('canvas');
  c.width = w;
  c.height = h;
  const ctx = c.getContext('2d');
  const img = ctx.createImageData(w, h);
  for (let i = 0; i < px.length; i++) {
    const v = px[i];
    if (transparentBlack && !v) continue;
    const [r, g, b] = rgbFrom565(v);
    img.data.set([r, g, b, 255], i * 4);
  }
  ctx.putImageData(img, 0, 0);
  return c;
}

async function fetchBytes(url) {
  const res = await fetch(url, { cache: 'no-store' });
  if (!res.ok) throw new Error(`${url}: ${res.status}`);
  return new Uint8Array(await res.arrayBuffer());
}

export function loadCritterSheet(animal) {
  if (!sheets.has(animal)) {
    sheets.set(animal, fetchBytes(`/api/critters/${animal}`).then((bytes) => {
      const anim = decodeAnimation(bytes);
      const frames = [];
      const boxes = [];
      for (let i = 0; i < anim.frameCount; i++) {
        const px = anim.frame(i);
        let x0 = SPRITE;
        let y0 = SPRITE;
        let x1 = 0;
        let y1 = 0;
        for (let y = 0; y < SPRITE; y++) {
          for (let x = 0; x < SPRITE; x++) {
            if (!px[y * SPRITE + x]) continue;
            x0 = Math.min(x0, x);
            y0 = Math.min(y0, y);
            x1 = Math.max(x1, x + 1);
            y1 = Math.max(y1, y + 1);
          }
        }
        boxes.push(x1 > x0 ? [x0, y0, x1, y1] : [0, 0, 0, 0]);
        frames.push(toCanvas(px, anim.width, anim.height, true));
      }
      return { frames, boxes };
    }).catch((e) => {
      sheets.delete(animal);
      throw e;
    }));
  }
  return sheets.get(animal);
}

// `version` changes when a file is uploaded again, so the preview fetches the new one.
export function loadBackgroundFile(id, version = 0) {
  const key = `${id}@${version}`;
  if (!files.has(key)) {
    files.set(key, fetchBytes(`/api/background/${id}`).then((bytes) => {
      const anim = decodeAnimation(bytes);
      const frames = [];
      for (let i = 0; i < anim.frameCount; i++) frames.push(toCanvas(anim.frame(i), anim.width, anim.height, false));
      return { width: anim.width, height: anim.height, frameMs: anim.frameMs, frames };
    }).catch((e) => {
      files.delete(key);
      throw e;
    }));
  }
  return files.get(key);
}

// For a page that changed its picture: forget the old one.
export function forgetBackgroundFile(id) {
  for (const key of [...files.keys()]) if (key.startsWith(`${id}@`)) files.delete(key);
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
      loading = fileKey;
      picture = null;
      if (fileKey) {
        loadBackgroundFile(b.file, spec.version || 0).then((p) => {
          if (loading !== fileKey) return;
          picture = p;
          started = performance.now();
          draw();
          run();
        }).catch(() => {});
      }
    }
    draw();
    run();
  }

  function animated() {
    return !!critter || (picture && picture.frames.length > 1);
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
      const n = picture.frames.length;
      const i = n > 1 ? Math.floor((performance.now() - started) / picture.frameMs) % n : 0;
      const k = Math.max(1, Math.floor(Math.min(w / picture.width, hgt / picture.height)));
      const pw = picture.width * k;
      const ph = picture.height * k;
      ctx.drawImage(picture.frames[i], Math.floor((w - pw) / 2), Math.floor((hgt - ph) / 2), pw, ph);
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
