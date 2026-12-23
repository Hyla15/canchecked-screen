// Texts, icons and pictures on a page of your own (web/js/model/item_art.js, item_icons.js, item_picture.js):
// the same as on the screen (dashcore/item_art.h), and see-through picture files.

import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { test } from 'node:test';

import { root } from '../../tools/cli.mjs';
import { SIDE, makeIcons } from '../../tools/make_icons.mjs';
import { decodeAnimation, encodeAnimation, firstFrameFile } from '../../web/js/model/boot_anim.js';
import { MAX_OF, isFull, itemSummary, normalizeCustom, normalizeItem } from '../../web/js/model/custom_layout.js';
import { keysOf } from '../../web/js/model/gauge_values.js';
import {
  MAX_TEXT_BYTES, TEXT_BASELINE, TEXT_SIZE, cutText, dropPicture, filesOf, fitInside, missingChars, plainText, shownText,
} from '../../web/js/model/item_art.js';
import { ICON_NAMES } from '../../web/js/model/item_icons.js';
import { buildItemPicture } from '../../web/js/model/item_picture.js';
import { backgroundFiles } from '../../web/js/profile/backup.js';

const SCREEN = { w: 466, h: 466 };
const cpp = (name) => readFileSync(join(root, 'lib/dashcore/src/dashcore', name), 'utf8');

test('the limits, the sizes and the icons are those of the firmware', () => {
  const layout = cpp('custom_layout.h');
  for (const [name, type] of [['Texts', 'text'], ['Icons', 'icon'], ['Pictures', 'picture']]) {
    assert.match(layout, new RegExp(`kMaxCustom${name} = ${MAX_OF[type]};`));
  }
  const art = cpp('item_art.h');
  assert.match(art, new RegExp(`kMaxTextBytes = ${MAX_TEXT_BYTES};`));
  assert.match(art, new RegExp(`kTextSize = ${TEXT_SIZE}f, kTextBaseline = ${TEXT_BASELINE}f;`));
  const names = [...cpp('item_art.cpp').matchAll(/ItemIcon::\w+: return "(\w+)"/g)].map(([, n]) => n);
  assert.deepEqual([...names, 'warning'], ICON_NAMES);
});

test('the icons on the screen are made from the drawings of the web page', () => {
  const file = readFileSync(join(root, 'assets/icons/icons.anim'));
  assert.deepEqual(new Uint8Array(file), makeIcons(), 'run node tools/make_icons.mjs');
  const a = decodeAnimation(file);
  assert.deepEqual([a.width, a.height, a.frameCount, a.palette[0]], [SIDE, SIDE, ICON_NAMES.length, 0]);
});

test('what the screen cannot show of a text', () => {
  assert.deepEqual(missingChars('Café 90°C é €'), ['é', '€']);
  assert.deepEqual(missingChars('OIL 100% ~ok~'), []);
  assert.equal(shownText('Café 90°C'), 'Caf 90°C');
  assert.equal(plainText('it’s “hot” – 90º…'), 'it\'s "hot" - 90°...');
  assert.equal(cutText('x'.repeat(60)).length, 48);
  assert.equal(cutText(`${'x'.repeat(47)}é`), 'x'.repeat(47), 'no half character');
});

test('items as the firmware stores them', () => {
  const at = { x: 10, y: 12, w: 100, h: 30 };
  assert.deepEqual(normalizeItem({ type: 'text', text: 'OIL', ...at, align: 'center', opacity: 100 }), { type: 'text', ...at, text: 'OIL', color: '#FFFFFF' });
  assert.deepEqual(normalizeItem({ type: 'text', text: 'OIL', ...at, align: 'left', color: '#ff8000', opacity: 40.4 }), { type: 'text', ...at, text: 'OIL', align: 'left', color: '#FF8000', opacity: 40 });
  assert.deepEqual(normalizeItem({ type: 'icon', icon: 'rocket', ...at, opacity: -3 }), { type: 'icon', ...at, icon: 'warning', color: '#FFFFFF', opacity: 0 });
  assert.deepEqual(normalizeItem({ type: 'picture', file: 12, ...at }), { type: 'picture', ...at, file: '12' });
  const c = normalizeCustom({ mode: 'free', w: 466, h: 466, items: [{ type: 'text', ...at }, { type: 'picture', file: '33', ...at }, { type: 'icon', icon: 'oil', ...at }] }, SCREEN);
  assert.deepEqual(c.items.map((it) => it.type), ['icon']);
  assert.deepEqual(keysOf(c.items[0]), []);
});

test('each kind has a limit of its own', () => {
  const icon = { type: 'icon', icon: 'oil', x: 0, y: 0, w: 40, h: 40 };
  const c = normalizeCustom({ mode: 'free', w: 466, h: 466, items: new Array(10).fill(icon) }, SCREEN);
  assert.equal(c.items.length, 8);
  assert.ok(isFull(c, { type: 'icon' }) && !isFull(c, { type: 'text' }) && !isFull(c, { type: 'value' }));
  assert.equal(itemSummary(c), '0 values and 8 icons');
});

// ---- pictures ------------------------------------------------------------------------------------------

function source(width, height, paint) {
  const rgba = new Uint8ClampedArray(width * height * 4);
  for (let y = 0; y < height; y++) for (let x = 0; x < width; x++) rgba.set(paint(x, y), (y * width + x) * 4);
  return { width, height, frames: [{ rgba }] };
}

test('a logo keeps its see-through parts, and its edges their colour', () => {
  // A red disc on nothing: what is see-through has a colour as well, which must not show.
  const disc = source(200, 100, (x, y) => (Math.hypot(x - 100, y - 50) < 40 ? [255, 0, 0, 255] : [0, 255, 0, 0]));
  const p = buildItemPicture(disc, { w: 100, h: 100 });
  assert.deepEqual([p.width, p.height, p.seeThrough], [100, 50, true]);
  const rgba = decodeAnimation(p.bytes).rgba(0);
  const at = (x, y) => [...rgba.subarray((y * 100 + x) * 4, (y * 100 + x) * 4 + 4)];
  assert.deepEqual(at(50, 25), [255, 0, 0, 255]);
  assert.deepEqual(at(2, 2), [0, 0, 0, 0]);
  let soft = 0;
  for (let i = 0; i < rgba.length; i += 4) {
    if (rgba[i + 3] === 0 || rgba[i + 3] === 255) continue;
    soft++;
    assert.deepEqual([...rgba.subarray(i, i + 3)], [255, 0, 0], 'no green edge');
  }
  assert.ok(soft > 20);
});

test('a photo is not see-through, and has at most 256 colours', () => {
  const photo = source(180, 180, (x, y) => [x, y, (x * y) % 256, 255]);
  const p = buildItemPicture(photo, { w: 155, h: 155 });
  assert.equal(p.seeThrough, false);
  const a = decodeAnimation(p.bytes);
  assert.equal(a.seen, null);
  assert.ok(a.palette.length <= 256 && a.palette.length > 200);
  assert.equal(new DataView(p.bytes.buffer).getUint16(14, true), 0, 'the same file as before there were flags');
});

test('many colours and soft edges together still fit in one palette', () => {
  const p = buildItemPicture(source(150, 150, (x, y) => [x, y, 255 - x, Math.min(255, y * 2)]), { w: 150, h: 150 });
  const a = decodeAnimation(p.bytes);
  assert.ok(a.palette.length <= 256);
  const rgba = a.rgba(0);
  let worst = 0;
  for (let i = 0; i < 150 * 150; i++) worst = Math.max(worst, Math.abs(rgba[i * 4 + 3] - Math.min(255, Math.floor(i / 150) * 2)));
  assert.ok(worst < 48, `opacity ${worst} off`);
});

test('a small picture is not enlarged on the way', () => {
  const p = buildItemPicture(source(16, 8, () => [1, 2, 3, 255]), { w: 160, h: 160 });
  assert.deepEqual([p.width, p.height], [16, 8]);
  assert.deepEqual(fitInside({ x: 0, y: 0, w: 160, h: 160 }, 16, 8), { x: 0, y: 40, w: 160, h: 80 });
});

test('a file of the first frame keeps what is see-through', () => {
  const none = 255 * 0x10000;
  const file = encodeAnimation({ width: 2, height: 1, frameMs: 50, frames: [[none, 0xf800], [0xf800, 0xf800]] });
  const first = decodeAnimation(firstFrameFile(file));
  assert.deepEqual([...first.rgba(0)], [0, 0, 0, 0, 255, 0, 0, 255]);
  // As older firmware reads it: without a look at the flags.
  const old = Uint8Array.from(file);
  old[14] = 0;
  assert.deepEqual([...decodeAnimation(old).frame(0)], [0, 0xf800]);
});

// ---- in use --------------------------------------------------------------------------------------------

test('a picture on a page counts as in use, also in a backup', () => {
  const pic = (file) => ({ type: 'picture', file, x: 0, y: 0, w: 40, h: 40 });
  const cfg = {
    pages: [
      { layout: 'custom', background: { type: 'picture', file: '2' }, custom: { items: [pic('5'), pic('2'), { type: 'icon', icon: 'oil' }] } },
      { layout: 'grid6', custom: { items: [pic('7')] } },
      { layout: 'grid6' },
    ],
  };
  assert.deepEqual(cfg.pages.map(filesOf), [['2', '5'], ['7'], []]);
  assert.deepEqual(backgroundFiles(cfg), ['2', '5', '7']);
  assert.deepEqual(dropPicture(cfg, '5'), [0]);
  assert.deepEqual(dropPicture(cfg, '5'), []);
  assert.deepEqual(filesOf(cfg.pages[0]), ['2']);
});
