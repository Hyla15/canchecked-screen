// Texts, icons and pictures in the editor of a page of "Your own" (layout_editor.js): how they look, their
// settings, and choosing a picture.

import { upload } from '../api.js';
import { ART_COLOR, MAX_TEXT_BYTES, TEXT_BASELINE, TEXT_SIZE, cutText, fitInside, missingChars, plainText, shownText } from '../model/item_art.js';
import { ICONS, ICON_NAMES, ICON_SIDE } from '../model/item_icons.js';
import { buildItemPicture } from '../model/item_picture.js';
import { LABEL_ALIGNS, normalizeAlign } from '../model/label_align.js';
import { field, h, modal, replace, segmented, svg } from '../ui.js';
import { loadFirstFrame } from './background_view.js';
import { readPicture } from './picture_upload.js';
import { f1 } from './shapes_svg.js';

export const NEW_TEXT = { type: 'text', text: 'Text', color: ART_COLOR };
export const NEW_ICON = { type: 'icon', icon: 'oil', color: ART_COLOR };

// ---- how they look -----------------------------------------------------------------------------------

// About how wide a character is in the screen's font (DejaVu Sans), to the em.
function charWidth(ch) {
  if (/[mwMW%@]/.test(ch)) return 0.93;
  if (/[iljI.,:;'|! ]/.test(ch)) return 0.32;
  if (/[frt()[\]/-]/.test(ch)) return 0.39;
  return /[A-Z]/.test(ch) ? 0.69 : 0.62;
}

function textSvg(r, it) {
  const text = shownText(it.text);
  const wide = [...text].reduce((a, ch) => a + charWidth(ch), 0);
  const size = Math.min(r.h * TEXT_SIZE, wide ? r.w / wide : Infinity);
  const align = normalizeAlign(it.align);
  const x = align === 'left' ? r.x : (align === 'right' ? r.x + r.w : r.x + r.w / 2);
  const anchor = { left: 'start', center: 'middle', right: 'end' }[align];
  return svg('text', {
    class: 'art-text', x: f1(x), y: f1(r.y + r.h / 2 + size * TEXT_BASELINE), 'fill-opacity': (it.opacity ?? 100) / 100,
    style: `fill:${it.color};font-size:${f1(size)}px;text-anchor:${anchor};dominant-baseline:alphabetic`,
  }, text);
}

// The shapes of an icon in one colour, on its own square.
function iconShapes(name, color) {
  const points = (list) => list.map((p) => p.join(',')).join(' ');
  return ICONS[name].shapes.map((s) => {
    if (s.dot) return svg('circle', { cx: s.dot[0], cy: s.dot[1], r: s.dot[2], fill: color });
    if (s.fill) return svg('polygon', { points: points(s.fill), fill: color });
    return svg(s.close ? 'polygon' : 'polyline', {
      points: points(s.line), fill: 'none', stroke: color, 'stroke-width': s.w, 'stroke-linecap': 'round', 'stroke-linejoin': 'round',
    });
  });
}

function iconSvg(r, it) {
  const at = fitInside(r, 1, 1);
  const scale = f1((at.w * 100) / ICON_SIDE) / 100;
  return svg('g', { class: 'art-icon', transform: `translate(${f1(at.x)} ${f1(at.y)}) scale(${scale})`, opacity: (it.opacity ?? 100) / 100 }, iconShapes(it.icon, it.color));
}

const urls = new Map();  // "<id>@<version>/<colour>" -> { width, height, url }, or null while it comes

// An uploaded picture as an SVG image takes it, in one colour when that is asked. null: it is not here yet;
// `ready` is called when it is.
function pictureUrl(id, version, color, ready) {
  const key = `${id}@${version}/${color || ''}`;
  if (urls.has(key)) return urls.get(key);
  urls.set(key, null);
  loadFirstFrame(id, version).then((p) => {
    const canvas = document.createElement('canvas');
    canvas.width = p.width;
    canvas.height = p.height;
    const c = canvas.getContext('2d');
    c.drawImage(p.frame(0), 0, 0);
    if (color) {
      c.globalCompositeOperation = 'source-in';
      c.fillStyle = color;
      c.fillRect(0, 0, p.width, p.height);
    }
    urls.set(key, { width: p.width, height: p.height, url: canvas.toDataURL() });
    ready();
  }).catch(() => urls.set(key, { missing: true }));
  return null;
}

function pictureSvg(r, it, pictures, ready) {
  const p = pictureUrl(it.file, pictures.version(it.file), it.color, ready);
  if (!p || p.missing) {
    return svg('text', { x: r.x + r.w / 2, y: r.y + r.h / 2, style: `font-size:${f1(Math.max(9, Math.min(16, r.w / 7)))}px` }, p ? 'No picture' : 'Loading…');
  }
  const at = fitInside(r, p.width, p.height);
  return svg('image', {
    class: 'art-picture', x: f1(at.x), y: f1(at.y), width: at.w, height: at.h, href: p.url, preserveAspectRatio: 'none', opacity: (it.opacity ?? 100) / 100,
  });
}

// The item in `r`. `ready()` is called when a picture that was not here yet has come.
export function artSvg(r, it, pictures, ready) {
  if (it.type === 'text') return textSvg(r, it);
  return it.type === 'icon' ? iconSvg(r, it) : pictureSvg(r, it, pictures, ready);
}

// ---- their settings ----------------------------------------------------------------------------------

function colorInput(it, { edit, live }) {
  const input = h('input', {
    type: 'color', value: (it.color || ART_COLOR).toLowerCase(), 'aria-label': 'Colour',
    oninput: () => live(() => { it.color = input.value.toUpperCase(); }),
    onchange: () => edit(() => { it.color = input.value.toUpperCase(); }),
  });
  return h('label', { class: 'row look-color' }, input, h('span', { class: 'grow' }, 'Colour'));
}

function opacitySlider(it, { editFrom, live }) {
  const text = () => `Opacity: ${it.opacity ?? 100} %`;
  const label = h('span', null, text());
  const set = () => {
    if (slider.value === '100') delete it.opacity;
    else it.opacity = Number(slider.value);
  };
  const slider = h('input', {
    type: 'range', min: 0, max: 100, step: 5, value: String(it.opacity ?? 100), 'aria-label': 'Opacity', 'data-look': 'opacity',
    oninput: () => {
      live(set);
      label.textContent = text();
    },
    onchange: () => editFrom(set),
  });
  return h('label', { class: 'field' }, label, slider);
}

function textParts(it, how) {
  const note = h('p', { class: 'small warn-text', role: 'status', style: { margin: 0 } });
  const say = () => {
    const missing = missingChars(it.text);
    note.hidden = !missing.length;
    note.textContent = missing.length
      ? `The screen does not have ${missing.map((ch) => (ch.trim() ? ch : 'an unusual space')).join(' ')} and leaves ${missing.length === 1 ? 'it' : 'them'} out. It has the letters A to Z, digits, common signs and °.` : '';
  };
  const typed = () => cutText(plainText(input.value));
  const input = h('input', {
    type: 'text', maxLength: MAX_TEXT_BYTES, value: it.text, 'aria-label': 'Text',
    oninput: () => {
      if (!typed()) return;
      how.live(() => { it.text = typed(); });
      say();
    },
    onchange: () => {
      if (typed()) how.edit(() => { it.text = typed(); });
      else input.value = it.text;  // without a text it would be no item
    },
  });
  say();
  return [
    field('Text', input), note,
    h('div', { class: 'field' }, h('span', null, 'Place'), segmented(LABEL_ALIGNS, normalizeAlign(it.align), (align) => how.edit(() => {
      if (align === 'center') delete it.align;
      else it.align = align;
    }), { label: 'Place of the text' })),
    colorInput(it, how), opacitySlider(it, how),
    h('p', { class: 'small muted', style: { margin: 0 } }, 'It is as large as fits in its place: drag a corner to change its size.'),
  ];
}

function iconParts(it, how) {
  return [
    h('div', { class: 'icon-tiles', role: 'group', 'aria-label': 'Icon' }, ICON_NAMES.map((name) => h('button', {
      type: 'button', class: `icon-tile${name === it.icon ? ' on' : ''}`, 'aria-pressed': String(name === it.icon), 'aria-label': ICONS[name].label, title: ICONS[name].label,
      onclick: () => how.edit(() => { it.icon = name; }),
    }, svg('svg', { viewBox: `0 0 ${ICON_SIDE} ${ICON_SIDE}`, 'aria-hidden': 'true' }, iconShapes(name, 'currentColor'))))),
    colorInput(it, how), opacitySlider(it, how),
  ];
}

function pictureParts(it, how) {
  const { pictures } = how;
  const p = pictureUrl(it.file, pictures.version(it.file), it.color, how.again);
  const at = p && !p.missing ? fitInside(it, p.width, p.height) : null;
  const other = at && Math.abs(at.w - p.width) > p.width * 0.1;
  return [
    h('div', { class: 'row' }, h('button', {
      type: 'button',
      onclick: async () => {
        const file = await choosePicture(it, pictures);
        if (file) how.edit(() => { it.file = file; });
      },
    }, 'Another picture…')),
    p && p.missing ? h('p', { class: 'small warn-text' }, 'This picture is not on the dashboard any more: the screen leaves it out.') : null,
    h('div', { class: 'field' }, h('span', null, 'Colours'), segmented([{ value: false, label: 'Its own' }, { value: true, label: 'One colour' }], !!it.color,
      (one) => how.edit(() => { if (one) it.color = ART_COLOR; else delete it.color; }), { label: 'Colours' })),
    it.color ? colorInput(it, how) : null,
    opacitySlider(it, how),
    other ? h('p', { class: 'small muted', style: { margin: 0 } },
      `This picture has ${p.width} × ${p.height} pixels and is shown at ${at.w} × ${at.h}. Choose it again from your phone to make it as sharp as the screen for this size.`) : null,
  ];
}

// The settings of `it`. `how`: { edit(fn), editFrom(fn), live(fn) } as for the G-meter (item_gmeter.js), `pictures`
// (see createLayoutEditor), and again(): draws the settings again.
export function artParts(it, how) {
  if (it.type === 'text') return textParts(it, how);
  return it.type === 'icon' ? iconParts(it, how) : pictureParts(it, how);
}

// ---- choosing a picture ------------------------------------------------------------------------------

// Asks for a picture: one that is on the dashboard, or one from the phone, which is made to fit `place`
// ({ w, h } in screen pixels) and uploaded. Resolves to its file ("1" .. "32"), or null.
export function choosePicture(place, pictures) {
  return modal('Which picture?', null, (done) => {
    const tiles = h('div', { class: 'bg-files' });
    const note = h('p', { class: 'small muted', role: 'status' }, 'Looking on the dashboard…');
    const choose = h('button', { type: 'button', class: 'primary', onclick: () => input.click() }, 'Choose from your phone');
    let gone = false;
    const say = (text, bad = false) => {
      note.className = `small ${bad ? 'warn-text' : 'muted'}`;
      note.textContent = text;
    };
    const finish = (v) => {
      gone = true;
      done(v);
    };
    const tile = (f) => {
      const pic = h('canvas', { class: 'bg-thumb art-thumb', width: 64, height: 64, 'aria-hidden': 'true' });
      loadFirstFrame(f.id, pictures.version(f.id)).then((p) => {
        const at = fitInside({ x: 0, y: 0, w: 64, h: 64 }, p.width, p.height);
        pic.getContext('2d').drawImage(p.frame(0), at.x, at.y, at.w, at.h);
      }).catch(() => {});
      return h('button', { type: 'button', class: 'bg-pick', onclick: () => finish(f.id) }, pic, h('span', { class: 'small' }, `Picture ${f.id}`));
    };
    const input = h('input', {
      type: 'file', accept: 'image/*', hidden: true,
      onchange: async () => {
        const file = input.files[0];
        input.value = '';
        if (!file) return;
        choose.disabled = true;
        say('Converting…');
        try {
          const built = buildItemPicture(await readPicture(file, pictures.screen(), 0), place);
          if (!built.bytes) throw new Error('This picture is too large for the dashboard.');
          await pictures.list(true);  // another phone may have taken a place
          const id = pictures.freePlace();
          if (!id) throw new Error('All places for pictures are in use. Remove one under "Background and colours" first.');
          if (gone) return;
          await upload(`/api/background/${id}`, new Blob([built.bytes]), (p) => say(`Uploading… ${Math.round(p * 100)} %`), { method: 'PUT' });
          await pictures.uploaded(id);
          if (!gone) finish(id);
        } catch (e) {
          choose.disabled = false;
          say(e.message, true);
        }
      },
    });
    pictures.list().then((files) => {
      replace(tiles, ...files.map(tile));
      if (!choose.disabled) {
        say(files.length ? 'See-through parts of a PNG or WebP stay see-through. Tap a picture that is on the dashboard, or choose a new one.'
          : 'See-through parts of a PNG or WebP stay see-through.');
      }
    }, () => say('The pictures on the dashboard could not be listed.', true));
    return {
      body: [tiles, note, h('div', { class: 'row' }, h('button', { type: 'button', onclick: () => finish(null) }, 'Cancel'), choose, input)],
      focus: () => choose.focus(),
    };
  });
}
