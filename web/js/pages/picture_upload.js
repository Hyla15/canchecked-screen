// A picture for the dashboard: a photo or GIF chosen on the phone, converted here to the
// dashboard's animation format (model/startup_upload.js) and uploaded. The startup screen's
// "Your own" and a page's picture or GIF background both use it.

import { upload } from '../api.js';
import { decodeAnimation } from '../model/boot_anim.js';
import { decodeGif } from '../model/gif.js';
import { FITS, MAX_UPLOAD_BYTES, buildStartupAnimation } from '../model/startup_upload.js';
import { h, readFile, segmented } from '../ui.js';
import { frameCanvas } from './background_view.js';

// Sizes of uploads in whole KB, so they compare with the limit (MAX_UPLOAD_BYTES) at a glance.
export function kb(bytes) {
  return `${Math.max(1, Math.round(bytes / 1024))} KB`;
}

// "200 × 200, 2 × 2 screen pixels per pixel, 12 frames, 1.2 s, then again". `b`: what
// buildStartupAnimation() made.
export function builtSummary(b, screen) {
  const scale = Math.min(Math.floor(screen.w / b.width), Math.floor(screen.h / b.height));
  const sharp = scale <= 1 ? 'full sharpness' : `${scale} × ${scale} screen pixels per pixel`;
  const motion = b.frameCount > 1 ? `${b.frameCount} frames, ${((b.frameCount * b.frameMs) / 1000).toFixed(1)} s, then again` : 'a still picture';
  const left = b.every > 1 ? ` (1 in ${b.every} frames of the GIF, to make it fit)` : '';
  return `${b.width} × ${b.height}, ${sharp}, ${motion}${left}`;
}

// Reads the chosen file: a GIF by our own reader (its frames for at most `gifMs`; 0: the first
// one), anything else by the browser (one picture), at most twice the screen size.
export async function readPicture(file, screen, gifMs) {
  const bytes = new Uint8Array(await readFile(file));
  if (bytes.length >= 6 && String.fromCharCode(...bytes.subarray(0, 3)) === 'GIF') {
    return decodeGif(bytes, { maxMs: gifMs || 1 });
  }
  let bitmap;
  try {
    bitmap = await createImageBitmap(file);
  } catch (e) {
    throw new Error('This file is not a picture the browser can read. Use a JPG, PNG, WebP or GIF.');
  }
  const limit = 2 * Math.max(screen.w, screen.h);
  const s = Math.min(1, limit / Math.max(bitmap.width, bitmap.height));
  const w = Math.max(1, Math.round(bitmap.width * s));
  const hgt = Math.max(1, Math.round(bitmap.height * s));
  const canvas = document.createElement('canvas');
  canvas.width = w;
  canvas.height = hgt;
  const c2d = canvas.getContext('2d');
  c2d.imageSmoothingQuality = 'high';
  c2d.drawImage(bitmap, 0, 0, w, hgt);
  if (bitmap.close) bitmap.close();
  return { width: w, height: hgt, frames: [{ rgba: c2d.getImageData(0, 0, w, hgt).data, delayMs: 1000 }] };
}

// A round black screen with an animation, as large as it is on the dashboard (scaled down).
// `anim` is a decoded animation or a promise of one (null: nothing to show).
export function animationView(anim, label, screen) {
  const canvas = h('canvas', { class: 'startup-preview', width: 1, height: 1, 'aria-label': label });
  const note = h('div', { class: 'small muted' });
  const box = h('div', { class: 'startup-box' }, h('div', { class: 'startup-screen' }, canvas), note);
  const show = (a) => {
    // The dashboard enlarges it by whole pixels; the preview circle is 200 px for the screen.
    const scale = Math.max(1, Math.min(Math.floor(screen.w / a.width), Math.floor(screen.h / a.height)));
    canvas.style.width = `${(a.width * scale * 200) / Math.max(screen.w, screen.h)}px`;
    canvas.style.height = `${(a.height * scale * 200) / Math.max(screen.w, screen.h)}px`;
    canvas.style.imageRendering = scale > 1 ? 'pixelated' : 'auto';
    canvas.width = a.width;
    canvas.height = a.height;
    const c2d = canvas.getContext('2d');
    const frames = Array.from({ length: a.frameCount }, (_, i) => frameCanvas(a.frame(i), a.width, a.height));
    let i = 0;
    const tick = () => {
      if (!canvas.isConnected) return;  // the card was drawn again
      c2d.drawImage(frames[i], 0, 0);
      i = (i + 1) % frames.length;
      if (frames.length > 1) setTimeout(tick, a.frameMs);
    };
    setTimeout(tick, 0);  // once the canvas is on the page
  };
  if (anim && typeof anim.then === 'function') {
    note.textContent = 'Loading the animation…';
    anim.then((a) => {
      note.textContent = '';
      if (a) show(a);
    }, () => { note.textContent = 'The animation could not be loaded from the dashboard.'; });
  } else if (anim) {
    show(anim);
  }
  return box;
}

// One picture being chosen, converted and uploaded. `render()` draws its card again after each
// step. `state` is null, or { name, source, fit, built, error, busy, progress } with the `tag`
// given to choose() (what the picture is for).
export function createPictureUpload(render) {
  let u = null;
  let opts = null;
  let uploadButton = null;  // of the last view()
  const set = (next) => {
    u = next;
    render();
  };
  const uploadText = () => (u.progress !== undefined ? `Uploading… ${Math.round(u.progress * 100)} %` : 'Upload to the dashboard');
  // Makes the animation (a long GIF takes a moment: the card shows "Converting…" first).
  const convert = (from) => {
    set({ ...from, built: null, error: null, busy: true });
    setTimeout(() => {
      if (!u || u.source !== from.source) return;  // another picture was chosen meanwhile
      try {
        set({ ...u, built: buildStartupAnimation(from.source, { fit: from.fit, screen: opts.screen, maxMs: opts.maxMs }), busy: false });
      } catch (e) {
        set({ ...u, error: e.message, busy: false });
      }
    }, 30);
  };

  return {
    get state() { return u; },
    // Forgets the picture without drawing the card again.
    clear() { u = null; },
    // `screen`; `fit`: the first fit (FITS); `maxMs`: how long a GIF may run; `still`: only
    // the first frame; `tag`: kept in the state.
    async choose(file, { screen, fit, maxMs, still = false, tag = {} }) {
      opts = { screen, maxMs };
      set({ ...tag, name: file.name, fit, busy: true });
      let source;
      try {
        source = await readPicture(file, screen, still ? 0 : maxMs);
      } catch (e) {
        set({ ...u, busy: false, error: e.message });
        return;
      }
      convert({ ...u, source: still ? { ...source, frames: [source.frames[0]] } : source });
    },
    // A reason it cannot be uploaded.
    fail(message) { set({ ...u, error: message }); },
    // Sends the converted picture to `url` (PUT). True once the dashboard has it; the picture
    // is then forgotten, and the caller draws the card again.
    async send(url) {
      const from = u;
      set({ ...from, busy: true, progress: 0 });
      try {
        await upload(url, new Blob([from.built.bytes]), (p) => {
          if (!u || !u.busy) return;
          u.progress = p;
          // Only its text: drawing the card again decodes the whole animation, every time.
          if (uploadButton) uploadButton.textContent = uploadText();
        }, { method: 'PUT' });
      } catch (e) {
        set({ ...from, busy: false, error: e.message });
        return false;
      }
      u = null;
      return true;
    },
    // The chosen picture as the dashboard will show it, its fit, its size and Upload / Cancel.
    view(screen, onUpload) {
      const info = u.error ? h('p', { class: 'small warn-text' }, u.error)
        : u.built ? h('p', { class: 'small muted' }, `${builtSummary(u.built, screen)} · ${kb(u.built.bytes.length)} of ${kb(MAX_UPLOAD_BYTES)}`)
          : h('p', { class: 'small muted' }, 'Converting…');
      const picked = u;
      uploadButton = h('button', { type: 'button', class: 'primary', disabled: !u.built || u.busy, onclick: onUpload }, uploadText());
      return [
        h('div', { class: 'small' }, `New: ${u.name}`),
        u.built ? animationView(decodeAnimation(u.built.bytes), `${u.name}, as the dashboard will show it`, screen) : null,
        segmented(FITS, u.fit, (fit) => { if (!picked.busy && fit !== picked.fit) convert({ ...picked, fit }); }, { wrap: true }),
        info,
        h('div', { class: 'row' }, uploadButton,
          h('button', { type: 'button', class: 'ghost', disabled: u.busy, onclick: () => set(null) }, 'Cancel')),
      ];
    },
  };
}
