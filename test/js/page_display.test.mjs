// The Display tab (web/js/pages/display.js and its cards) against the mock server: what a person
// can change there, and what the dashboard gets when it is saved. The editor of a page of "Your
// own" has its own test (page_layout_editor.test.mjs).

import assert from 'node:assert/strict';
import { after, afterEach, before, beforeEach, test } from 'node:test';

import { byText, control, enter, hasText, press, until, wait } from './fake_browser.mjs';
import { makeGif } from './gif_maker.mjs';
import { pageBench, startDashboard } from './mock_dashboard.mjs';
import * as display from '../../web/js/pages/display.js';
import { designValues } from '../../web/js/model/gauge.js';
import { DESIGNS } from '../../web/js/model/gauge_design.js';
import { builtSummary } from '../../web/js/pages/picture_upload.js';
import { decodeAnimation, encodeAnimation } from '../../web/js/model/boot_anim.js';
import { forgetBackgroundFile } from '../../web/js/pages/background_view.js';

let dash;
let bench;
let view;
let original;  // the screen settings at the start; every test begins with them
const JSON_TYPE = { 'Content-Type': 'application/json' };
before(async () => {
  dash = await startDashboard();
  original = (await (await fetch('/api/screen')).json()).config;
});
after(() => dash.stop());
beforeEach(async () => {
  await fetch('/api/screen', { method: 'PUT', body: JSON.stringify(original), headers: JSON_TYPE });
  bench = pageBench(dash);
  ({ view } = bench);
});
afterEach(() => bench.close());

const card = (title) => view.children.find((c) => c.querySelector('h2, summary')?.textContent.startsWith(title));
const savebar = () => document.body.querySelector('.savebar');
const saved = () => dash.asked('PUT /api/screen').at(-1)?.body;
// The config as the page would save it now (kept in the draft of this tab).
const draft = () => JSON.parse(sessionStorage.getItem('draft.display')).draft;

async function open(titles = []) {
  await bench.open(display);
  for (const t of titles) card(t).open = true;
  await until(() => hasText(view, 'text', 'RPM'), 'the preview');
}
async function save() {
  const n = dash.asked('PUT /api/screen').length;
  press(savebar(), 'Save');
  await until(() => dash.asked('PUT /api/screen').length > n && savebar().hidden, 'the save');
  return saved();
}
async function changeElsewhere(change) {
  const screen = await (await fetch('/api/screen')).json();
  await fetch('/api/screen', { method: 'PUT', body: JSON.stringify({ ...screen.config, ...change }), headers: JSON_TYPE });
  dash.requests.length = 0;
}

test('settings that are too large are refused', async () => {
  const answer = await fetch('/api/screen', { method: 'PUT', body: JSON.stringify({ ...original, x: 'x'.repeat(96 * 1024) }), headers: JSON_TYPE });
  assert.equal(answer.status, 413);
  assert.deepEqual((await (await fetch('/api/screen')).json()).config, original);
});

// ---- pages ---------------------------------------------------------------------------------------

test('opens with the pages, the first one selected, and nothing to save', async () => {
  await open();
  assert.ok(hasText(view, 'span', '2 of 8'));
  assert.ok(hasText(card('Pages'), 'span', 'On screen'));
  assert.equal(byText(view, 'button', 'On screen now').disabled, true);
  assert.equal(savebar().hidden, true);
  assert.equal(display.isDirty(), false);
  bench.leave();
  assert.equal(savebar(), null);
  assert.equal(bench.live.listeners.size, 0);
});

test('notes of the dashboard are shown once', async () => {
  dash.answers['GET /api/screen'] = { json: { gen: 1, config: original, warnings: ['Too many pages.', 'The rest was left out.'] } };
  await open();
  assert.deepEqual(bench.toasts, [['The dashboard noted: Too many pages. The rest was left out.', 'info']]);
});

test('add, move and delete pages', async () => {
  await open();
  press(view, '+ Add page');
  assert.ok(hasText(view, 'h2', 'Page 3'));
  assert.equal(savebar().hidden, false);
  assert.equal(display.isDirty(), true);
  control(view, 'Move page 3 up').click();
  assert.ok(hasText(view, 'h2', 'Page 2'), 'the selected page moves along');
  control(view, 'Move page 1 down').click();
  assert.ok(hasText(view, 'h2', 'Page 1'));
  control(view, 'Move page 1 down').click();
  assert.ok(hasText(view, 'h2', 'Page 2'));
  control(view, 'Move page 3 up').click();
  assert.ok(hasText(view, 'h2', 'Page 3'));
  assert.ok(hasText(view, 'span', 'On screen after saving'));
  press(view, 'Delete');
  press(await bench.dialog(), 'Cancel');
  await wait(5);
  assert.ok(hasText(view, 'span', '3 of 8'));
  press(view, 'Delete');
  press(await bench.dialog(), 'Delete');
  await until(() => hasText(view, 'span', '2 of 8'));
  assert.ok(hasText(view, 'h2', 'Page 2'));
  for (let i = 0; i < 6; i++) press(view, '+ Add page');
  assert.equal(byText(view, 'button', '+ Add page').disabled, true);

  press(savebar(), 'Discard');
  press(await bench.dialog(), 'Cancel');
  await wait(5);
  assert.equal(savebar().hidden, false);
  press(savebar(), 'Discard');
  press(await bench.dialog(), 'Discard');
  await until(() => savebar().hidden);
  assert.ok(hasText(view, 'span', '2 of 8'));
});

// Chooses a layout of the selected page by its name.
const pick = (name) => view.querySelectorAll('.layout-card').find((b) => b.querySelector('.name').textContent === name).click();

test('another layout keeps the choices of the old one', async () => {
  await open();
  control(view, 'Choose automatically').click();
  enter(control(view, 'Value of Main value'), 'clt');
  pick('Grid');
  pick('Grid');
  assert.equal(control(view, 'Choose automatically').checked, true);
  pick('One big + four small');
  assert.equal(control(view, 'Choose automatically').checked, false);
  assert.equal(control(view, 'Value of Main value').value, 'clt');
  const cfg = await save();
  assert.equal(cfg.pages[0].assign[0], 'clt');
  assert.deepEqual(Object.keys(cfg.pages[0].saved), ['grid6']);
  assert.deepEqual(bench.toasts.at(-1), ['Saved. The screen shows it now.', 'ok']);
});

test('"Choose automatically" goes off once it is known what the screen shows', async () => {
  const go = bench.hold('POST /api/preview');
  await bench.open(display);
  assert.equal(control(view, 'Choose automatically').disabled, true, 'every place would be empty');
  go();
  await until(() => !control(view, 'Choose automatically').disabled, 'the preview');
  control(view, 'Choose automatically').click();
  assert.deepEqual(draft().pages[0].assign, ['rpm', 'clt', 'afr', 'batt', 'oil_temp']);
});

test('a value that is not saved yet has no picture in a fixed layout, and the page says so', async () => {
  await open(['Values and alerts (']);
  const add = () => control(view, 'Value to add');
  enter(add(), '__signals');
  await until(() => hasText(add(), 'option', /^TPS \(ME1_/), 'the signals');
  const key = byText(add(), 'option', /^TPS \(ME1_/).value;
  enter(add(), key);
  control(view, 'Choose automatically').click();
  enter(control(view, 'Value of Small 2'), key);
  await until(() => hasText(view, 'p', /: in the picture after Save\.$/), 'the note');
  await save();
  await until(() => !hasText(view, 'p', /: in the picture after Save\.$/), 'the picture');
});

test('values by hand start as the screen has them now', async () => {
  await open();
  assert.equal(control(view, 'Value of Main value').disabled, true);
  control(view, 'Choose automatically').click();
  assert.deepEqual(draft().pages[0].assign, ['rpm', 'clt', 'afr', 'batt', 'oil_temp']);
  enter(control(view, 'Value of Small 2'), '');
  assert.deepEqual(draft().pages[0].assign, ['rpm', 'clt', '', 'batt', 'oil_temp']);
  const shown = () => view.querySelector('.page-preview').textContent;
  await until(() => shown().includes('RPM') && !shown().includes('AFR'), 'the preview');
  card('Values and alerts (').open = true;
  control(view, 'Show RPM').click();
  assert.ok(hasText(control(view, 'Value of Main value'), 'option', 'RPM (off in the value list)'));
  await until(() => shown().includes('CLT') && !shown().includes('RPM'), 'the preview without the value that is off');
  assert.equal(control(view, 'Value of Main value').value, 'rpm', 'the page still has it, for when it is on again');
  control(view, 'Choose automatically').click();
  assert.equal(draft().pages[0].assign, 'auto');
});

test('gauges for the whole page or one place, and the settings of the layout', async () => {
  await open();
  press(view, 'Gauges');
  assert.deepEqual(draft().pages[0].styles, ['gauge', 'gauge', 'gauge', 'gauge', 'gauge']);
  assert.ok(byText(view, 'div', 'One big + four small · values chosen automatically · 5 gauges'));
  assert.ok(view.textContent.includes('Only when the main value shows a number, not a gauge.'));
  await until(() => view.querySelector('.page-preview .gauge'), 'the dials in the preview');
  enter(control(view, 'How Main value shows its value'), 'number');
  enter(control(view, 'How Small 1 shows its value'), 'both');
  for (const n of [2, 3, 4]) enter(control(view, `How Small ${n} shows its value`), 'number');
  assert.deepEqual(draft().pages[0].styles, ['number', 'both']);
  assert.ok(byText(view, 'div', / · 1 gauge$/));
  press(view, 'Numbers');
  assert.equal(draft().pages[0].styles, undefined);

  control(view, 'Bar under the main value').click();
  const end = () => control(view, 'Bar end');
  for (const [typed, used] of [['8000.4', '8000'], ['999999', '100000'], ['x', '7500']]) {
    enter(end(), typed);
    assert.equal(end().value, used);
  }
  assert.deepEqual((await save()).pages[0].settings, { bigBar: false, barMax: 7500 });
});

// The editor of "Your own" on this tab; tap selects one of its items.
const editorSvg = () => view.querySelector('.editor');
function tapItem(text) {
  const item = editorSvg().querySelectorAll('.item').find((g) => hasText(g, 'text', text));
  const at = { clientX: 0, clientY: 0, pointerId: 1 };
  item.fire('pointerdown', at);
  editorSvg().fire('pointerup', at);
}

test('a layout of your own starts as a copy of the page', async () => {
  await open();
  pick('Your own');
  await until(() => editorSvg(), 'the editor');
  const page = draft().pages[0];
  assert.equal(page.layout, 'custom');
  assert.ok(page.custom.items.some((i) => i.type === 'value' && i.key === 'rpm'));

  // The page is drawn again, but not under a finger.
  const finger = { clientX: 0, clientY: 0, pointerId: 1 };
  editorSvg().querySelector('.item').fire('pointerdown', finger);
  const dragged = editorSvg();
  control(card('Shift lights'), 'Shift lights').click();
  assert.equal(editorSvg() === dragged, true);
  editorSvg().fire('pointerup', finger);
  assert.ok(editorSvg().querySelector('.shift-dot'));

  const chip = byText(view, 'button', '+ Vertical line');
  chip.fire('keydown', { key: 'Enter' });
  await until(() => hasText(view, 'h3', 'Vertical line'), 'the line');
  assert.ok(byText(view, 'div', /^Your own · \d values, 1 line/));
  // Holding still on the slider: it stays the same one, nothing is drawn again under the finger.
  const slider = control(view, 'Thickness of the line');
  dash.requests.length = 0;
  slider.value = '12';
  slider.fire('input');
  await wait(400);
  assert.equal(control(view, 'Thickness of the line') === slider, true);
  assert.deepEqual(dash.asked('POST /api/preview'), []);
  slider.fire('change');
  assert.equal(draft().pages[0].custom.items.at(-1).w, 12);

  tapItem('RPM');
  press(control(view, 'Place of the label'), 'Left');
  assert.equal(draft().pages[0].custom.items[0].labelAlign, 'left');
  press(view, 'Gauge');
  byText(view, 'button', /Ring$/).click();
  press(view, 'Make this the default look');
  assert.deepEqual(draft().gaugeLook, { design: 'ring' });
  press(view, 'Undo');
  assert.equal(draft().gaugeLook, undefined);
  press(view, 'Make this the default look');
  assert.deepEqual(draft().gaugeLook, { design: 'ring' });
  byText(view, 'button', /Classic$/).click();
  press(view, 'Make this the default look');
  assert.equal(draft().gaugeLook, undefined, 'the look of the firmware is not stored');

  const config = await save();
  assert.equal(config.pages[0].layout, 'custom');
  pick('One big + four small');
  assert.equal(draft().pages[0].layout, 'big1small4');
  pick('Your own');
  await until(() => editorSvg());
  assert.deepEqual(draft().pages[0].custom, config.pages[0].custom, 'and back');
});

// As a browser does it: the button that goes down takes the focus, so the change of the field comes before the click.
async function tapAfterTyping(input, value, button) {
  input.focus();
  input.value = value;
  button.fire('mousedown');
  input.fire('change');
  input.blur();
  if (button.tagName === 'INPUT') button.focus();
  await wait(20);
  button.fire('mouseup');
  if (button.isConnected && button.tagName !== 'INPUT') button.click();
}

test('the tap that ends the typing in a field also does what it was for', async () => {
  await open(['Pages']);
  pick('Your own');
  await until(() => editorSvg());
  press(view, 'Advanced');
  tapItem('RPM');
  const items = () => draft().pages[0].custom.items;
  const n = items().length;
  await tapAfterTyping(control(view, 'Width'), '200', byText(view, 'button', 'Remove'));
  assert.equal(items().length, n - 1);
  press(view, 'Undo');
  assert.equal(items().find((it) => it.key === 'rpm').w, 200, 'the number was taken first');

  // Another field: it keeps the cursor, and the panel is drawn again once it is left.
  tapItem('RPM');
  const height = control(view, 'Height');
  await tapAfterTyping(control(view, 'Width'), '9999', height);
  await wait(50);
  assert.ok(height.isConnected);
  assert.equal(document.activeElement, height);
  height.blur();
  await until(() => !height.isConnected, 'the panel of now');
  assert.equal(control(view, 'Width').value, '466');
});

test('a layout of your own starts empty when there is no preview to copy', async () => {
  await open();
  dash.answers['POST /api/preview'] = { status: 500 };
  pick('Your own');
  await until(() => editorSvg(), 'the editor');
  assert.deepEqual(draft().pages[0].custom.items, []);
});

test('show a page on the screen, saving first when there is something to save', async () => {
  await open();
  byText(card('Pages'), 'button', /^Page 2/).click();
  press(view, 'Show on screen');
  await bench.toasted('Page 2 is on the screen now.');
  await until(() => hasText(view, 'button', 'On screen now'));

  byText(card('Pages'), 'button', /^Page 1/).click();
  dash.answers['POST /api/page'] = { status: 400, json: { error: 'The screen is busy.' } };
  press(view, 'Show on screen');
  await bench.toasted('The screen is busy.');

  control(view, 'Pixel shift').click();
  press(view, 'Show on screen');
  press(await bench.dialog(), 'Cancel');
  await wait(5);
  assert.equal(saved(), undefined);
  press(view, 'Show on screen');
  press(await bench.dialog(), 'Save and show');
  await until(() => saved());
  assert.equal(saved().activePage, 0);
  assert.equal(saved().pixelShift, false);
});

test('the alarm for a lost signal: on unless turned off, also in settings from before it', async () => {
  assert.equal('signalLostAlert' in original, false);
  await open(['Values and alerts (']);
  const values = () => card('Values and alerts (');
  const toggle = () => control(values(), 'Alarm when a signal is lost');
  assert.equal(toggle().checked, true);
  assert.ok(!hasText(values(), 'p', /has no RPM/));
  toggle().click();
  assert.equal((await save()).signalLostAlert, false);
  assert.equal(toggle().checked, false);
  toggle().click();
  assert.equal('signalLostAlert' in (await save()), false);
  assert.equal((await (await fetch('/api/screen')).json()).config.signalLostAlert, undefined, 'on again on the dashboard');
});

test('the alarm for a lost signal says what it cannot know without an RPM', async () => {
  const cat = await (await fetch('/api/catalog')).json();
  cat.channels.find((c) => c.id === 'rpm').mapped = false;
  dash.answers['GET /api/catalog'] = { json: cat };
  await open(['Values and alerts (']);
  assert.ok(hasText(card('Values and alerts ('), 'p', /has no RPM/));
});

test('a save that fails keeps the changes; notes of the dashboard are shown', async () => {
  await open();
  control(view, 'Pixel shift').click();
  dash.answers['PUT /api/screen'] = { status: 500, json: { error: 'The storage is full.' } };
  press(savebar(), 'Save');
  assert.equal(byText(savebar(), 'button', 'Saving…').disabled, true);
  await bench.toasted('Not saved: The storage is full.');
  await until(() => hasText(savebar(), 'button', 'Save'));
  assert.equal(display.isDirty(), true);
  dash.answers['PUT /api/screen'] = { json: { ok: true, gen: 2, warnings: ['', 'X was left out.'] } };
  press(savebar(), 'Save');
  await bench.toasted('Saved. Note: X was left out.');
});

test('no edits while saving; saved is saved, also when reading it back fails', async () => {
  await open();
  control(view, 'Pixel shift').click();
  let asked = 0;
  dash.answers['PUT /api/screen'] = () => {
    asked++;
    assert.equal(view.inert, true, 'the form is off');
    dash.answers['GET /api/screen'] = { status: 500 };
    return null;
  };
  press(savebar(), 'Save');
  await bench.toasted('Saved. The screen shows it now.');
  assert.equal(asked, 1);
  assert.equal(view.inert, false);
  assert.equal(display.isDirty(), false);
  assert.equal(sessionStorage.getItem('draft.display'), null);
  assert.equal(control(view, 'Pixel shift').checked, false);

  // Left while it saves: the next tab can be used.
  delete dash.answers['GET /api/screen'];
  control(view, 'Pixel shift').click();
  press(savebar(), 'Save');
  assert.equal(view.inert, true);
  bench.leave();
  assert.equal(view.inert, false);
});

test('a draft from before a reload comes back', async () => {
  await open();
  control(view, 'Pixel shift').click();
  byText(card('Pages'), 'button', /^Page 2/).click();
  const kept = sessionStorage.getItem('draft.display');
  bench.leave();
  // The knob changed the page meanwhile; the draft follows that.
  await fetch('/api/page', { method: 'POST', body: '{"index":1}', headers: JSON_TYPE });
  sessionStorage.setItem('draft.display', kept);
  await bench.open(display);
  assert.equal(display.isDirty(), true);
  assert.ok(hasText(view, 'h2', 'Page 2'));
  assert.equal(control(view, 'Pixel shift').checked, false);
  assert.equal((await save()).activePage, 1);
});

test('a draft from before a change elsewhere asks which one to keep', async () => {
  await open();
  control(view, 'Pixel shift').click();
  bench.leave();
  await changeElsewhere({ refresh: 9 });
  await bench.open(display);
  assert.ok(hasText(view, 'button', 'Use theirs'));
});

test('follows changes made elsewhere while there is nothing unsaved', async () => {
  await open();
  await changeElsewhere({ refresh: 9 });
  bench.live.say({ gen: 999 });
  bench.live.say({ t: 'other', gen: 1000 });
  await until(() => control(view, 'Refresh speed').value === '9');
  await changeElsewhere({ activePage: 1 });
  document.fire('visibilitychange');
  await until(() => hasText(card('Pages'), 'button', /^Page 2On screen/));
  dash.offline = true;
  bench.live.say({ gen: 1001, pg: 7 });
  await wait(20);
  assert.equal(savebar().hidden, true, 'no answer: it asks again later');
});

test('a page shown by the knob is followed without losing the edits', async () => {
  await open();
  control(view, 'Pixel shift').click();
  await changeElsewhere({ activePage: 1 });
  bench.live.say({ gen: 999 });
  await until(() => hasText(card('Pages'), 'button', /^Page 2On screen after saving/));
  assert.equal(control(view, 'Pixel shift').checked, false);
  assert.ok(!hasText(view, 'button', 'Use theirs'));
});

test('a number that is being typed stays when the page on the screen is switched', async () => {
  await open(['Values and alerts (']);
  byText(list(), 'button', /^CLT/).click();
  press(list(), '+ Add alert');
  const limit = control(list(), 'Limit');
  limit.focus();
  enter(limit, '10');
  await changeElsewhere({ activePage: 1 });  // a swipe over the screen
  bench.live.say({ gen: 999 });
  await until(() => dash.asked('GET /api/screen').length, 'the look at what changed');
  await wait(20);
  assert.ok(limit.isConnected, 'the same field');
  enter(limit, '105');
  limit.blur();
  await until(() => hasText(card('Pages'), 'button', /^Page 2On screen after saving/), 'the page, once nobody types');
  const kept = await save();
  assert.equal(kept.values.find((v) => v.key === 'clt').alerts[0].limit, 105);
  assert.equal(kept.activePage, 1);
});

test('Save while somebody types still sees what another phone saved', async () => {
  await open(['Values and alerts (']);
  byText(list(), 'button', /^CLT/).click();
  press(list(), '+ Add alert');
  control(list(), 'Limit').focus();  // on an iPhone a tap on a button leaves the cursor where it was
  await changeElsewhere({ refresh: 9 });
  bench.live.say({ gen: 999 });
  press(savebar(), 'Save');
  await until(() => hasText(view, 'button', 'Keep mine'), 'the question');
  await wait(20);
  assert.equal(dash.asked('PUT /api/screen').length, 0);
});

test('a number that cannot be used is said, and not left out without a word', async () => {
  await open(['Values and alerts (']);
  byText(list(), 'button', /^CLT/).click();
  press(list(), '+ Add alert');
  enter(control(list(), 'Limit'), '105');
  for (const [label, wrong, says, right] of [
    ['Seconds it must last before it comes on', '90', 'Not used yet: this has to be 0 to 60 seconds.', '9'],
    ['Seconds it stays at least', '601', 'Not used yet: this has to be 0 to 600 seconds.', '5'],
    ['Limit', '', 'Not used yet: this has to be a number.', '110']]) {
    enter(control(list(), label), wrong);
    assert.ok(hasText(list(), 'div', says), says);
    press(savebar(), 'Save');
    await bench.toasted(`Not saved: "${label}"`);
    await wait(10);
    assert.equal(dash.asked('PUT /api/screen').length, 0);
    enter(control(list(), label), right);
    assert.ok(control(list(), label).parentNode.querySelector('.bad-text').hidden);
    bench.toasts.length = 0;
  }
  assert.deepEqual((await save()).values.find((v) => v.key === 'clt').alerts, [
    { when: 'above', limit: 110, style: 'number', color: '#FF0000', forMs: 9000, keepMs: 5000 }]);
});

test('a draft that the browser does not keep is asked about before the tab is left', async () => {
  await open();
  control(view, 'Pixel shift').click();
  assert.equal(await display.canLeave(), true, 'it is kept');
  sessionStorage.blocked = true;
  control(view, 'Pixel shift').click();
  control(view, 'Pixel shift').click();
  const leaving = display.canLeave();
  press(await bench.dialog(), 'Stay');
  assert.equal(await leaving, false);
  sessionStorage.blocked = false;
  await save();
  assert.equal(await display.canLeave(), true);
});

test('what another phone saved while this one was out of reach is not undone without asking', async () => {
  await open();
  control(view, 'Pixel shift').click();
  await changeElsewhere({ refresh: 9 });
  dash.requests.length = 0;
  press(savebar(), 'Save');  // no live message has told about it
  await until(() => hasText(view, 'button', 'Keep mine'), 'the question');
  await wait(20);
  assert.equal(dash.asked('PUT /api/screen').length, 0);
  press(savebar(), 'Save');  // without an answer it asks again
  await wait(20);
  assert.equal(dash.asked('PUT /api/screen').length, 0);
  press(view, 'Keep mine');
  await until(() => !hasText(view, 'button', 'Keep mine'));
  const now = await save();
  assert.deepEqual([now.refresh, control(view, 'Pixel shift').checked], [5, false]);
});

for (const [choice, refresh, pixelShift] of [['Use theirs', '9', true], ['Keep mine', '5', false]]) {
  test(`changed here and elsewhere: "${choice}"`, async () => {
    await open();
    control(view, 'Pixel shift').click();
    await changeElsewhere({ refresh: 9 });
    bench.live.say({ gen: 999 });
    await until(() => hasText(view, 'button', choice), 'the question');
    press(view, choice);
    await until(() => !hasText(view, 'button', choice));
    assert.equal(control(view, 'Refresh speed').value, refresh);
    assert.equal(control(view, 'Pixel shift').checked, pixelShift);
    assert.equal(display.isDirty(), choice === 'Keep mine');
    if (choice === 'Keep mine') assert.equal((await save()).refresh, 5);
  });
}

test('a preview that cannot be made says why; a layout that does not fit too', async () => {
  dash.answers['POST /api/preview'] = { status: 500, json: { error: 'The dashboard is busy.' } };
  await bench.open(display);
  await until(() => hasText(view, 'p', 'Preview not available: The dashboard is busy.'));
  dash.answers['POST /api/preview'] = {
    json: { screen: { w: 466, h: 466, round: true }, fallback: true, layout: 'grid6', slots: [{ name: 'a', kind: 'value' }] },
  };
  control(view, 'Pixel shift').click();
  await until(() => hasText(view, 'div', 'This layout does not fit the screen; the dashboard shows Grid instead.'));
});

test('a redraw keeps the control that was used in its place', async () => {
  await open(['Background and colours']);
  const type = byText(look(), 'button', 'Picture');
  type.closest('[data-keep]').rect = { left: 0, top: 40, width: 10, height: 10 };
  type.fire('pointerdown');
  type.click();  // drawn again: the new one stands at 0 in the fake browser
  assert.deepEqual(window.scrolled[0], [0, -40]);
});

test('the gallery puts a gauge over the whole screen of a new page', async () => {
  await open();
  press(view, '+ Full-screen gauge…');
  let gallery = await bench.dialog();
  assert.equal(gallery.querySelectorAll('[data-choice]').length, 20);
  press(gallery, 'Cancel');
  await wait(5);
  assert.ok(hasText(view, 'span', '2 of 8'));

  press(view, '+ Full-screen gauge…');
  gallery = await bench.dialog();
  gallery.querySelector('[data-choice="halves"]').click();
  await until(() => hasText(view, 'span', '3 of 8'));
  assert.ok(hasText(view, 'h2', 'Page 3'));
  const page = draft().pages[2];
  assert.equal(page.layout, 'custom');
  const [item] = page.custom.items;
  assert.deepEqual([item.key, item.x, item.y, item.w, item.h, item.style, item.look], ['rpm', 2, 2, 462, 462, 'both', { design: 'halves' }]);
  assert.equal(item.parts.filter((p) => p.key).length, 2);
  assert.match(bench.toasts.at(-1)[0], /^Page 3: Half rings with RPM, /);

  // Peak: its value keeps the highest from now on.
  press(view, '+ Full-screen gauge…');
  (await bench.dialog()).querySelector('[data-choice="peak"]').click();
  await until(() => hasText(view, 'span', '4 of 8'));
  assert.equal(draft().values.find((v) => v.key === draft().pages[3].custom.items[0].key).peak, 'max');
  assert.deepEqual((await save()).pages[2].custom.items[0], item);
  for (let i = 0; i < 4; i++) press(view, '+ Add page');
  assert.equal(byText(view, 'button', '+ Full-screen gauge…').disabled, true);
});

// The pictures of the designs with more than one value show a number for each of them.
function allFilled(root, where) {
  for (const { value: design } of DESIGNS) {
    if (designValues(design) < 2) continue;
    const texts = root.querySelector(`[data-choice="${design}"]`).querySelectorAll('.plate-text').map((t) => t.textContent);
    assert.ok(texts.filter((t) => /\d/.test(t)).length >= designValues(design), `${where}, ${design}: ${texts}`);
  }
}

test('with an empty profile the designs show sample values, and a gauge that stays empty says why', async () => {
  const call = async (method, path, body) => {
    const r = await fetch(path, { method, body: JSON.stringify(body), headers: JSON_TYPE });
    assert.ok(r.ok, `${method} ${path}: ${r.status}`);
  };
  const files = { 'profile.json': { schema: 1, id: 'my_ecu', name: 'My ECU' }, 'mapping.json': { schema: 1, channels: {} }, 'signals.json': { schema: 1, messages: [] } };
  for (const [name, body] of Object.entries(files)) await call('PUT', `/api/profiles/file?id=my_ecu&name=${name}`, body);
  await call('POST', '/api/profiles/commit', { id: 'my_ecu', files: Object.keys(files) });
  await call('POST', '/api/profiles/active', { id: 'my_ecu' });
  try {
    // Also with one value in the list: there is nothing else to fill the other places with.
    for (const values of [original.values, [{ key: 'rpm' }]]) {
      await call('PUT', '/api/screen', { ...original, values });
      await bench.open(display);
      press(view, '+ Full-screen gauge…');
      const gallery = await bench.dialog();
      allFilled(gallery, 'the gallery');
      gallery.querySelector('[data-choice="halves"]').click();
      await until(() => hasText(view, 'span', '3 of 8'));

      const editor = () => view.querySelector('.layout-editor');
      const names = values.length > 1 ? 'RPM, CLT and Oil T' : 'RPM';
      const why = editor().querySelector('.banner');
      assert.ok(why.textContent.startsWith(`The gauge with ${names} is empty. The profile in use does not say where ${values.length > 1 ? 'they are' : 'it is'} in the messages of your ECU. `), why.textContent);
      assert.ok(hasText(editor(), 'p', /not in the CAN data/) === false, 'said once');
      const item = editor().querySelector('.editor .item');
      assert.deepEqual(item.querySelectorAll('.plate-text').map((t) => t.textContent), ['No values'], 'on the page a value that is missing stays away');
      press(why, 'Open Profiles');
      assert.equal(bench.navigated.at(-1), 'profiles');

      item.fire('pointerdown', { clientX: 0, clientY: 0, pointerId: 1 });
      editor().querySelector('.editor').fire('pointerup', { clientX: 0, clientY: 0, pointerId: 1 });
      allFilled(await until(() => editor().querySelector('.design-choice'), 'the panel of the gauge'), 'the panel');
      if (values.length > 1) {
        byText(editor(), 'button', '+ AFR').fire('keydown', { key: 'Enter' });
        const showAs = await bench.dialog();
        allFilled(showAs, 'Show as');
        showAs.querySelector('[data-choice="number"]').click();
      }
      bench.leave();
      sessionStorage.removeItem('draft.display');
      for (const child of [...view.children]) child.remove();
    }
  } finally {
    await call('POST', '/api/profiles/active', { id: 'me442' });
    await call('DELETE', '/api/profiles?id=my_ecu');
  }
});

// ---- values --------------------------------------------------------------------------------------

const list = () => card('Values and alerts (');

test('a value gets its own label, unit, decimals and gauge range', async () => {
  await open(['Values and alerts (']);
  const i = original.values.findIndex((v) => v.key === 'rpm');
  byText(list(), 'button', /^RPMrpm/).click();
  enter(control(list(), 'Label'), 'Revs');
  assert.ok(hasText(list(), 'div', 'Revs'));
  enter(control(list(), 'Unit'), 'x1');
  enter(control(list(), 'Decimals'), '1');
  enter(control(list(), 'Gauge from'), '9000');
  assert.ok(hasText(list(), 'div', /^The end must be above the start/));
  enter(control(list(), 'Gauge to'), '9500,5');
  assert.ok(hasText(list(), 'div', /^For the gauges of this value\./));
  assert.deepEqual(draft().values[i], { key: 'rpm', label: 'Revs', unit: 'x1', decimals: 1, gaugeMin: 9000, gaugeMax: 9500.5 });
  enter(control(list(), 'Label'), '');
  assert.ok(hasText(list(), 'div', 'RPM'));
  assert.deepEqual((await save()).values[i], { key: 'rpm', unit: 'x1', decimals: 1, gaugeMin: 9000, gaugeMax: 9500.5 });
  byText(list(), 'button', /^RPMrpm · x1 · 1 decimals/).click();
  assert.ok(!hasText(list(), 'span', 'Label'), 'closed again');
});

test('a value gets a colour gradient, and loses it again', async () => {
  await open(['Values and alerts (']);
  const value = () => draft().values.find((v) => v.key === 'clt');
  byText(list(), 'button', /^CLTclt/).click();
  const toggle = () => control(list(), 'Colour gradient');
  toggle().checked = true;
  toggle().fire('change');
  assert.equal(value().gradient.points.length, 3);
  enter(control(list(), 'Point 1: value'), '35');
  enter(control(list(), 'Point 1: colour'), '#0000ff');
  press(list(), 'Meter');
  assert.deepEqual([value().gradient.on, value().gradient.points[0]], ['meter', { at: 35, color: '#0000FF' }]);
  const now = value().gradient;
  assert.deepEqual((await save()).values.find((v) => v.key === 'clt').gradient, now);
  toggle().checked = false;
  toggle().fire('change');
  assert.ok(!('gradient' in value()));
});

// Limits and gauge ends are typed in the unit a value is shown in; what is saved stays in °C,
// kPa and km/h, so another unit changes no alert.
test('units: for the whole dashboard, and for one value', async () => {
  await open(['Values and alerts (', 'Units']);
  const value = (key) => draft().values.find((v) => v.key === key);
  const units = () => card('Units');
  assert.equal(units().querySelector('summary').textContent, 'Units: °C, kPa, km/h');
  byText(list(), 'button', /^CLTclt · °C/).click();
  press(list(), '+ Add alert');
  enter(control(list(), 'Limit'), '110');

  enter(control(units(), 'Temperature'), 'degF');
  assert.equal(units().querySelector('summary').textContent, 'Units: °F, kPa, km/h');
  assert.ok(hasText(list(), 'div', 'clt · °F · 0 decimals'));
  assert.ok(hasText(list(), 'div', 'Alerts: above 230'));
  assert.equal(control(list(), 'Limit').value, '230');
  assert.equal(control(list(), 'Gauge to').placeholder, '260');
  enter(control(list(), 'Limit'), '239');
  enter(control(list(), 'Gauge to'), '250');
  assert.equal(value('clt').alerts[0].limit, 115);
  assert.equal(value('clt').gaugeMax, 121.111111);
  await until(() => hasText(view, 'text', '°F'), 'the preview in °F');

  // One value that differs from the rest.
  assert.deepEqual(control(list(), 'Unit').children.map((o) => o.textContent), ['As the whole dashboard (°F)', '°C', '°F']);
  enter(control(list(), 'Unit'), 'degC');
  assert.equal(control(list(), 'Limit').value, '115');
  assert.equal(control(list(), 'Gauge to').value, '121.111111');
  enter(control(list(), 'Unit'), '');
  assert.equal(control(list(), 'Gauge to').value, '250');
  const body = await save();
  assert.deepEqual(body.units, { temperature: 'degF' });
  assert.equal(body.values.find((v) => v.key === 'clt').showIn, undefined);
  enter(control(units(), 'Temperature'), 'degC');
  assert.equal(draft().units, undefined);
});

test('the highest or lowest value: behind the label of a number, a mark on a gauge', async () => {
  await changeElsewhere({ pages: [{ layout: 'grid6', assign: ['clt', 'oil_press', '', '', '', ''], settings: {}, styles: ['number', 'both'] }], activePage: 0 });
  await bench.open(display);
  card('Values and alerts (').open = true;
  await until(() => hasText(view, 'text', 'CLT'), 'the preview');
  const lines = () => view.querySelector('.page-preview .gauge').querySelectorAll('polygon').length;
  const before = lines();
  byText(list(), 'button', /^CLTclt · /).click();
  assert.deepEqual(control(list(), 'Also show').children.map((o) => o.textContent),
    ['Nothing', 'The highest since the start', 'The lowest while the engine runs']);
  enter(control(list(), 'Also show'), 'max');
  await until(() => hasText(view, 'text', 'CLT max'), 'the number with its peak');
  byText(list(), 'button', /^Oil Poil_press · /).click();
  enter(control(list(), 'Also show'), 'min');
  await until(() => lines() > before, 'the mark on the dial');
  const body = await save();
  assert.equal(body.values.find((v) => v.key === 'clt').peak, 'max');
  assert.equal(body.values.find((v) => v.key === 'oil_press').peak, 'min');
  assert.equal(control(list(), 'Also show').value, 'min');
  enter(control(list(), 'Also show'), '');
  assert.equal('peak' in draft().values.find((v) => v.key === 'oil_press'), false);
});

test('a unit that was typed before stays a text, and the page says so', async () => {
  const values = original.values.map((v) => (v.key === 'oil_press' ? { ...v, unit: 'psi', alerts: [{ when: 'below', limit: 100, style: 'number', color: '#FF0000' }] } : v));
  await changeElsewhere({ values, units: { pressure: 'bar' } });
  await open(['Values and alerts (']);
  byText(list(), 'button', /^Oil Poil_press · psi · 0 decimals/).click();
  assert.ok(hasText(list(), 'p', /^"psi" is only a text: the number is not converted\./));
  assert.equal(control(list(), 'Limit').value, '100');
  enter(control(list(), 'Unit'), 'psi');
  assert.ok(!hasText(list(), 'p', /is only a text/));
  assert.deepEqual(draft().values.find((v) => v.key === 'oil_press').showIn, 'psi');
  assert.equal(control(list(), 'Limit').value, '14.5038', 'what was 100 kPa');
});

test('the bar of the main value and the speed to stand still at, in the chosen unit', async () => {
  const pages = [{ layout: 'big1small4', assign: ['oil_press', '', '', '', ''], settings: { bigBar: true, barMin: 0, barMax: 700 }, background: { type: 'gif', file: '1' } }];
  await changeElsewhere({ pages, activePage: 0, units: { pressure: 'bar', speed: 'mph' }, stillWhileDriving: { enabled: true, speed: 97, rpm: 2500 } });
  await bench.open(display);
  await until(() => hasText(view, 'span', 'Bar end (bar)'), 'the settings');
  assert.equal(control(view, 'Bar end (bar)').value, '7');
  enter(control(view, 'Bar end (bar)'), '8.5');
  assert.equal(draft().pages[0].settings.barMax, 850);
  assert.equal(control(view, 'Speed (mph)').value, '60');
  enter(control(view, 'Speed (mph)'), '50');
  assert.equal(draft().stillWhileDriving.speed, 80);
});

test('the list of values: order, off, remove and add', async () => {
  await open(['Values and alerts (']);
  const keys = () => draft().values.map((v) => v.key);
  byText(list(), 'button', /^RPMrpm/).click();
  press(list(), '↓ Later');
  assert.equal(keys().indexOf('rpm'), 1);
  press(list(), '↑ Earlier');
  assert.equal(keys().indexOf('rpm'), 0);
  press(list(), 'Remove');
  assert.ok(!keys().includes('rpm'));
  control(list(), 'Show CLT').click();
  assert.equal(draft().values.find((v) => v.key === 'clt').enabled, false);
  assert.equal(list().querySelector('summary').textContent, `Values and alerts (${original.values.length - 2} on, no alerts)`);

  const add = () => control(list(), 'Value to add');
  enter(add(), '');
  enter(add(), 'rpm');
  assert.equal(keys().at(-1), 'rpm');
  assert.ok(hasText(list(), 'span', 'Label'), 'its editor is open');
  enter(add(), '__signals');
  await until(() => hasText(add(), 'option', /^TPS \(ME1_/), 'the signals');
  const signal = byText(add(), 'option', /^TPS \(ME1_/).value;
  enter(add(), signal);
  assert.equal(keys().at(-1), signal);
  assert.ok(hasText(list(), 'span', 'No data'), 'until it is saved');
  assert.ok((await save()).values.some((v) => v.key === signal));
});

// The value of the list whose second line begins with `text`.
const itemOf = (text) => [...list().querySelectorAll('.item')].find((it) => hasText(it, 'div', text));

test('one value minus another: added, changed, used as any other value, and removed everywhere', async () => {
  await open(['Values and alerts (']);
  press(list(), '+ One value minus another');
  assert.deepEqual(draft().differences, [{ id: 1, a: 'afr', b: 'afr_target' }]);
  assert.equal(draft().values.at(-1).key, 'diff1');
  assert.ok(hasText(list(), 'div', /^AFR minus AFR tgt/));
  assert.ok(!hasText(itemOf(/^AFR minus/), 'span', 'No data'), 'the profile has both');

  enter(control(list(), 'The value'), 'oil_temp');
  assert.deepEqual(draft().differences, [{ id: 1, a: 'oil_temp', b: 'clt' }], 'and something that goes with it');
  enter(control(list(), 'The value that is taken off'), 'iat');
  enter(control(list(), 'Label'), 'Oil over air');
  enter(control(list(), 'Unit'), 'degF');
  enter(control(list(), 'Decimals'), '1');
  press(list(), '+ Add alert');
  enter(control(list(), 'Limit'), '90');
  const cfg = await save();
  assert.deepEqual(cfg.differences, [{ id: 1, a: 'oil_temp', b: 'iat' }]);
  const { alerts, ...value } = cfg.values.at(-1);
  assert.deepEqual(value, { key: 'diff1', label: 'Oil over air', showIn: 'degF', decimals: 1 });
  assert.equal(alerts[0].limit, 50, '90 degrees Fahrenheit more is 50 degrees Celsius more');
  const cat = await (await fetch('/api/catalog')).json();
  assert.deepEqual(cat.values.slice(-4).map((v) => v.key), ['g_lat', 'g_long', 'g_total', 'diff1']);

  byText(list(), 'button', /^RPMrpm/).click();
  press(list(), '+ Add alert');
  enter(control(list(), 'Condition'), 'diff1');
  byText(list(), 'button', /^Oil over air/).click();
  press(list(), 'Remove', 'button');
  // Of its alert first, then of the value itself.
  assert.equal(draft().differences.length, 1);
  [...list().querySelectorAll('button')].filter((b) => b.textContent === 'Remove').at(-1).click();
  await until(() => hasText(document.body, 'button', 'Cancel'), 'the question');
  press(document.body.querySelector('.overlay'), 'Remove');
  await until(() => !draft().values.some((v) => v.key === 'diff1'), 'it to go');
  assert.equal(draft().differences, undefined);
  assert.equal(draft().values.find((v) => v.key === 'rpm').alerts[0].if, undefined);
  assert.equal((await save()).differences, undefined);
});

test('the G-forces of the dashboard are values to add, also without CAN', async () => {
  await open(['Values and alerts (']);
  enter(control(list(), 'Value to add'), 'g_lat');
  assert.ok(!hasText(itemOf(/^g_lat/), 'span', 'No data'));
  assert.ok((await save()).values.some((v) => v.key === 'g_lat'));
});

test('alerts: limits, bits, texts and colours', async () => {
  await open(['Values and alerts (']);
  const alerts = () => draft().values.find((v) => v.key === 'clt').alerts;
  byText(list(), 'button', /^CLT/).click();
  press(list(), '+ Add alert');
  assert.deepEqual(alerts(), [{ when: 'above', limit: 0, style: 'number', color: '#FF0000' }]);
  enter(control(list(), 'Limit'), '105,5');
  assert.equal(alerts()[0].limit, 105.5);
  enter(control(list(), 'Limit'), 'x');
  assert.equal(control(list(), 'Limit').getAttribute('aria-invalid'), 'true');
  enter(control(list(), 'Limit'), '110');
  assert.equal(control(list(), 'Limit').getAttribute('aria-invalid'), 'false');
  enter(control(list(), 'When'), 'below');
  enter(control(list(), 'How it shows'), 'flash');
  enter(control(list(), 'Alert colour'), '#ff8800');
  enter(control(list(), 'Text on the screen'), 'TOO COLD');
  assert.deepEqual(alerts(), [{ when: 'below', limit: 110, style: 'flash', color: '#FF8800', text: 'TOO COLD' }]);

  enter(control(list(), 'When'), 'bit');
  const bit = control(list(), 'Bit number (0 to 31)');
  enter(bit, '40');
  assert.equal(bit.getAttribute('aria-invalid'), 'true');
  enter(bit, '3');
  assert.deepEqual(alerts(), [{ when: 'bit', bit: 3, style: 'flash', color: '#FF8800', text: 'TOO COLD' }]);
  for (let i = 0; i < 3; i++) press(list(), '+ Add alert');
  assert.ok(!hasText(list(), 'button', '+ Add alert'), 'four at most');
  assert.equal((await save()).values.find((v) => v.key === 'clt').alerts.length, 4);
  assert.ok(hasText(list(), 'div', 'Alerts: TOO COLD (bit 3), above 0, above 0, above 0'));
  control(list(), 'Show CLT').click();
  assert.ok(hasText(list(), 'p', 'This value is off, so its alerts are off too.'));
  for (let i = 0; i < 4; i++) control(list(), 'Remove this alert').click();
  assert.equal(alerts(), undefined);
});

test('an alert only if another value is there too, and only when it lasts', async () => {
  await open(['Values and alerts (']);
  const alert = () => draft().values.find((v) => v.key === 'oil_press').alerts[0];
  byText(list(), 'button', /^Oil P/).click();
  press(list(), '+ Add alert');
  enter(control(list(), 'When'), 'below');
  enter(control(list(), 'Limit'), '100');
  assert.equal(control(list(), 'Condition').value, '');
  assert.ok(!hasText(list(), 'option', 'Only if Oil P is'));
  enter(control(list(), 'Condition'), 'rpm');
  assert.deepEqual(alert().if, { key: 'rpm', when: 'above', limit: 500 });
  enter(control(list(), 'When the condition is true'), 'below');
  enter(control(list(), 'When the condition is true'), 'above');
  enter(control(list(), 'Limit of the condition'), '');
  assert.equal(control(list(), 'Limit of the condition').getAttribute('aria-invalid'), 'true');
  enter(control(list(), 'Limit of the condition'), '1500');
  enter(control(list(), 'Seconds it must last before it comes on'), '2');
  const { alerts } = (await save()).values.find((v) => v.key === 'oil_press');
  assert.deepEqual(alerts, [{
    when: 'below', limit: 100, style: 'number', color: '#FF0000', if: { key: 'rpm', when: 'above', limit: 1500 }, forMs: 2000,
  }]);
  assert.ok(hasText(list(), 'div', 'Alerts: below 100 if RPM above 1500 for 2 s'));

  // A value without data: that alert would never come.
  const noData = () => hasText(list(), 'p', /^There is no data for Lambda in this profile/);
  assert.ok(!noData());
  enter(control(list(), 'Condition'), 'lambda');
  assert.ok(noData());
  enter(control(list(), 'Condition'), '');
  assert.equal(alert().if, undefined);
  assert.throws(() => control(list(), 'Limit of the condition'));
});

test('an alert for a time, and only on the pages with its value', async () => {
  await open(['Values and alerts (']);
  byText(list(), 'button', /^CLT/).click();
  press(list(), '+ Add alert');
  press(list(), '+ Add alert');
  const alerts = () => draft().values.find((v) => v.key === 'clt').alerts;
  const all = (label) => [...list().querySelectorAll('label')].filter((l) => l.textContent.startsWith(label)).map((l) => l.querySelector('input'));
  assert.deepEqual(all('Show as long as it lasts').map((s) => s.checked), [true, true], 'the default');
  assert.deepEqual(all('Show on other pages too').map((s) => s.checked), [true, true], 'the default');
  assert.throws(() => control(list(), 'Seconds it shows at most'));

  all('Show as long as it lasts')[1].click();
  assert.equal(alerts()[1].showMs, 10000);
  const seconds = control(list(), 'Seconds it shows at most');
  enter(seconds, '0');
  assert.equal(seconds.getAttribute('aria-invalid'), 'true');
  enter(seconds, '5');
  all('Show on other pages too')[1].click();
  const plain = { when: 'above', limit: 0, style: 'number', color: '#FF0000' };
  const saved = (await save()).values.find((v) => v.key === 'clt').alerts;
  assert.deepEqual(saved, [plain, { ...plain, showMs: 5000, otherPages: false }], 'each alert has its own');

  all('Show as long as it lasts')[1].click();
  all('Show on other pages too')[1].click();
  assert.deepEqual(alerts(), [plain, plain]);

  // It stays a minute at least, over the whole screen; "at most" then starts with that.
  enter(control(list(), 'Seconds it stays at least'), '60');
  enter(control(list(), 'How it shows'), 'screen');
  all('Show as long as it lasts')[0].click();
  assert.deepEqual(alerts()[0], { ...plain, style: 'screen', keepMs: 60000, showMs: 60000 });
  assert.equal((await save()).values.find((v) => v.key === 'clt').alerts[0].style, 'screen');
});

test('alerts on a bit mask use the names of the DBC', async () => {
  await open(['Values and alerts (']);
  enter(control(list(), 'Value to add'), 'protection_flags');
  await until(() => hasText(list(), 'p', /one of these bits is on/), 'the names');
  const alert = () => draft().values.find((v) => v.key === 'protection_flags').alerts[0];
  press(list(), '+ Add alert');
  enter(control(list(), 'When'), 'bit');
  assert.equal(alert().text, 'Oil Temperature', 'the name is the text');
  enter(control(list(), 'Bit'), '1');
  assert.deepEqual([alert().bit, alert().text], [1, 'Oil Pressure']);
  assert.equal(control(list(), 'Text on the screen').value, 'Oil Pressure');
  enter(control(list(), 'Text on the screen'), 'OIL!');
  enter(control(list(), 'Bit'), '0');
  assert.equal(alert().text, 'OIL!', 'a text of your own stays');
});

test('no bit alerts on a value of more than 24 bits', async () => {
  const signals = await (await fetch('/api/signals')).json();
  signals.messages.flatMap((m) => m.signals).find((s) => s.name === 'EPS_Ev_Msk').len = 32;
  dash.answers['GET /api/signals'] = { json: signals };
  await open(['Values and alerts (']);
  enter(control(list(), 'Value to add'), 'protection_flags');
  press(list(), '+ Add alert');
  await until(() => hasText(list(), 'option', 'Bit is on (not for more than 24 bits)'), 'the signal');
  const bit = () => control(list(), 'When').options.find((o) => o.value === 'bit');
  assert.equal(bit().disabled, true);
  const warning = () => hasText(list(), 'p', /cannot tell the bits apart/);
  assert.ok(!warning());

  // One that was made before: it can still be seen and changed, and says what is wrong.
  await changeElsewhere({ values: [{ key: 'rpm' }, { key: 'protection_flags', alerts: [{ when: 'bit', bit: 1, style: 'flash', color: '#FF0000' }] }] });
  bench.leave();
  sessionStorage.removeItem('draft.display');
  await open(['Values and alerts (']);
  byText(list(), 'button', /^Prot/).click();
  await until(warning, 'the warning');
  assert.equal(control(list(), 'When').value, 'bit');
  enter(control(list(), 'When'), 'above');
  assert.ok(!warning());
});

// ---- pages that switch by themselves ----------------------------------------------------------------

test('a rule for a page: made, changed, moved and removed', async () => {
  await open(['Pages that switch']);
  const c = () => card('Pages that switch');
  assert.equal(c().querySelector('summary').textContent, 'Pages that switch by themselves');
  press(c(), '+ Add rule');
  assert.deepEqual(draft().pageRules, [{ key: 'rpm', when: 'above', limit: 6000, page: 1 }]);
  assert.equal(c().querySelector('summary').textContent, 'Pages that switch by themselves (1)');
  assert.ok(hasText(c(), 'div', '1. RPM above 6000: page 2'));
  assert.ok(hasText(c(), 'p', /^Over again under 5800,/));

  // Another value brings a limit of its own scale; it is typed in the unit that is shown.
  const units = card('Units');
  units.open = true;
  enter(control(units, 'Temperature'), 'degF');
  enter(control(c(), 'Value of rule 1'), 'clt');
  assert.equal(draft().pageRules[0].limit, 100);
  assert.equal(control(c(), 'Limit of rule 1').value, '212');
  enter(control(c(), 'Limit of rule 1'), '230');
  enter(control(c(), 'Above or below, rule 1'), 'below');
  enter(control(c(), 'Seconds of rule 1'), '2.5');
  enter(control(c(), 'Page of rule 1'), '0');
  assert.deepEqual(draft().pageRules, [{ key: 'clt', when: 'below', limit: 110, page: 0, forMs: 2500 }]);
  assert.ok(hasText(c(), 'p', /^Over again above 233.6 °F,/));
  enter(control(c(), 'Limit of rule 1'), '');
  assert.equal(draft().pageRules[0].limit, 110, 'nothing is no limit');
  enter(control(c(), 'Seconds of rule 1'), '500');
  assert.equal(draft().pageRules[0].forMs, 60000);
  enter(control(c(), 'Seconds of rule 1'), '0');
  assert.equal(draft().pageRules[0].forMs, undefined);

  press(c(), '+ Add rule');
  control(c(), 'Move rule 2 up').click();
  assert.deepEqual(draft().pageRules.map((r) => r.key), ['rpm', 'clt']);
  assert.deepEqual((await save()).pageRules.map((r) => r.key), ['rpm', 'clt']);
  assert.deepEqual((await (await fetch('/api/screen')).json()).config.pageRules, saved().pageRules);
  for (let i = 0; i < 6; i++) press(c(), '+ Add rule');
  assert.equal(byText(c(), 'button', '+ Add rule').disabled, true);
  for (let i = 0; i < 8; i++) control(c(), 'Remove rule 1').click();
  assert.equal(draft().pageRules, undefined);
  assert.equal((await save()).pageRules, undefined);
  assert.equal((await (await fetch('/api/screen')).json()).config.pageRules, undefined);
});

test('a page that is moved or deleted, and what the question says about its rules', async () => {
  await changeElsewhere({ pageRules: [{ key: 'rpm', when: 'above', limit: 6000, page: 1 }] });
  await open(['Pages that switch']);
  control(view, 'Move page 2 up').click();
  assert.equal(draft().pageRules[0].page, 0);
  control(view, 'Move page 1 down').click();
  byText(view, 'button', /^Page 2/).click();
  press(view, 'Delete');
  await until(() => hasText(document.body, 'button', 'Cancel'), 'the question');
  const overlay = document.body.querySelector('.overlay');
  assert.ok(overlay.textContent.includes('So is rule 1, which shows it by itself.'));
  press(overlay, 'Delete');
  await until(() => draft().pages.length === 1);
  assert.equal(draft().pageRules, undefined);
  assert.equal(byText(card('Pages that switch'), 'button', '+ Add rule').disabled, true, 'nothing to switch to');
});

test('a difference that a rule looks at: the question names the rule', async () => {
  await changeElsewhere({
    values: [...original.values, { key: 'diff1' }], differences: [{ id: 1, a: 'oil_temp', b: 'iat' }],
    pageRules: [{ key: 'rpm', when: 'above', limit: 6000, page: 1 }, { key: 'diff1', when: 'above', limit: 40, page: 1 }],
  });
  await open(['Values and alerts (']);
  [...list().querySelectorAll('.item')].at(-1).querySelector('button').click();
  [...list().querySelectorAll('button')].filter((b) => b.textContent === 'Remove').at(-1).click();
  await until(() => hasText(document.body, 'button', 'Cancel'), 'the question');
  const overlay = document.body.querySelector('.overlay');
  assert.ok(overlay.textContent.includes('Rule 2 under "Pages that switch by themselves" looks at it and goes too.'));
  press(overlay, 'Remove');
  await until(() => sessionStorage.getItem('draft.display'), 'it to go');
  assert.deepEqual(draft().pageRules.map((r) => r.key), ['rpm']);
});

test('a rule that has its page on the screen: said, without drawing the editor again', async () => {
  await changeElsewhere({ pageRules: [{ key: 'rpm', when: 'above', limit: 6000, page: 1 }] });
  await open();
  const gen = (await (await fetch('/api/screen')).json()).gen;
  const badge = () => view.querySelectorAll('.badge.on').map((b) => [b.closest('button').textContent.slice(0, 6), b.textContent]);
  assert.deepEqual(badge(), [['Page 1', 'On screen']]);
  assert.ok(hasText(view, 'button', 'On screen now'));
  const preview = view.querySelector('.page-preview');
  bench.live.say({ gen, page: 1, rule: 1 });
  assert.deepEqual(badge(), [['Page 2', 'On screen by rule 1']]);
  assert.ok(view.textContent.includes('A rule can show another one for a while; after it page 1 comes back.'));
  assert.ok(hasText(view, 'button', 'Show on screen'), 'page 1 can be asked for');
  assert.equal(view.querySelector('.page-preview'), preview);
  bench.live.say({ gen, page: 0 });
  assert.deepEqual(badge(), [['Page 1', 'On screen']]);
});

test('saving does not choose a page, "Save and show" does', async () => {
  await open();
  enter(control(card('Screen'), 'Refresh speed'), '7');
  const asked = dash.asked('POST /api/page').length;
  await save();
  assert.equal(dash.asked('POST /api/page').length, asked);
  enter(control(card('Screen'), 'Refresh speed'), '3');
  byText(view, 'button', /^Page 2/).click();
  press(view, 'Show on screen');
  await until(() => hasText(document.body, 'button', 'Save and show'), 'the question');
  press(document.body.querySelector('.overlay'), 'Save and show');
  await until(() => dash.asked('POST /api/page').length > asked && savebar().hidden, 'the page');
  assert.deepEqual(dash.asked('POST /api/page').at(-1).body, { index: 1 });
  assert.ok(hasText(view, 'button', 'On screen now'));
});

// ---- shift lights and startup screen ----------------------------------------------------------------

test('the label of a number: left, in the middle or right, for the page or one place', async () => {
  await open();
  const label = () => view.querySelectorAll('.page-preview text').find((t) => t.textContent === 'RPM');
  const all = () => control(view, 'Labels of the numbers');
  const of = (name) => control(view, `Label of ${name}`);
  const pressed = (group) => group.querySelector('.on')?.textContent;
  assert.equal(pressed(all()), 'Middle');
  assert.match(label().style.cssText, /text-anchor:middle/);
  press(all(), 'Left');
  assert.deepEqual(draft().pages[0].labelAligns, ['left', 'left', 'left', 'left', 'left']);
  assert.match(label().style.cssText, /text-anchor:start/);
  control(of('Main value'), 'Right').click();
  assert.equal(draft().pages[0].labelAligns[0], 'right');
  assert.match(label().style.cssText, /text-anchor:end/);
  assert.equal(pressed(all()), undefined, 'they differ now');

  // A gauge has its label in the dial; the number that comes back has it where it was.
  enter(control(view, 'How Main value shows its value'), 'gauge');
  assert.throws(() => of('Main value'), /No control/);
  assert.equal(pressed(all()), 'Left', 'the rest is the same');
  press(view, 'Gauges');
  assert.throws(all, /No control/);
  press(view, 'Numbers');
  assert.deepEqual((await save()).pages[0].labelAligns, ['right', 'left', 'left', 'left', 'left']);
  press(all(), 'Middle');
  assert.equal((await save()).pages[0].labelAligns, undefined);
});

test('shift lights: on, and the RPM to shift at', async () => {
  await open(['Shift lights']);
  const c = () => card('Shift lights');
  control(c(), 'Shift lights').click();
  assert.deepEqual(draft().shiftLight, { enabled: true, rpm: 6500 });
  assert.equal(c().querySelector('.layout-card.on').querySelectorAll('.shift-dot').length, 11);
  assert.ok(c().textContent.includes('Green from 5200 · Orange from 5850 · Red from 6283 · All flash at 6500 rpm'));
  for (const [typed, used] of [['7200.4', 7200], ['100', 1000], ['99999', 20000], ['', 6500]]) {
    enter(control(c(), 'Shift at (RPM)'), typed);
    assert.equal(draft().shiftLight.rpm, used);
  }
  assert.equal(shownLights().length, 11, 'in the preview');
  assert.ok(!c().textContent.includes('has no RPM'));
  assert.equal(c().querySelector('summary').textContent, 'Shift lights: shift at 6500 rpm');
});

test('a cold engine: a lower RPM in a colour of its own, also with the usual lights off', async () => {
  await open(['Shift lights']);
  const c = () => card('Shift lights');
  const on = () => control(c(), 'Lower RPM while the engine is cold');
  assert.equal(on().checked, false);
  assert.ok(c().textContent.includes('sends nothing to the ECU and never changes its rev limiter'), 'also before it is on');
  on().click();
  assert.deepEqual(draft().coldEngine, { enabled: true, key: 'oil_temp', below: 70, rpm: 4000, color: '#378ADD' });
  assert.equal(draft().shiftLight.enabled, false);
  assert.equal(c().querySelector('summary').textContent, 'Shift lights: cold at 4000 rpm');
  assert.ok(c().textContent.includes('Without a temperature the lights work as usual'));
  assert.ok(!c().textContent.includes('The active profile has no'));

  enter(control(c(), 'Shift at while cold (RPM)'), '3500');
  enter(control(c(), 'Cold below'), '65.5');
  enter(control(c(), 'Colour while the engine is cold'), '#00a0ff');
  enter(control(c(), 'How warm the engine is'), 'clt');
  const want = { enabled: true, key: 'clt', below: 65.5, rpm: 3500, color: '#00A0FF' };
  assert.deepEqual(draft().coldEngine, want);
  enter(control(c(), 'Cold below'), '');
  assert.equal(draft().coldEngine.below, 65.5, 'nothing is no limit');
  assert.deepEqual((await save()).coldEngine, want);
  assert.deepEqual((await (await fetch('/api/screen')).json()).config.coldEngine, want);

  // In Fahrenheit: the same limit, and 5 degrees Celsius of room are 9.
  const kind = card('Units');
  kind.open = true;
  enter(control(kind, 'Temperature'), 'degF');
  assert.equal(control(c(), 'Cold below').value, '149.9');
  assert.ok(c().textContent.includes('only 9 °F under the limit'));
  enter(control(c(), 'Cold below'), '158');
  assert.equal(draft().coldEngine.below, 70);

  // The usual lights come first when they are earlier.
  control(c(), 'Shift lights').click();
  enter(control(c(), 'Shift at (RPM)'), '3000');
  assert.ok(c().textContent.includes('3000 rpm counts then too'));
  assert.equal(c().querySelector('summary').textContent, 'Shift lights: shift at 3000 rpm, cold at 3000 rpm');

  // Off, with everything as it was at the start: nothing is left of it.
  enter(control(c(), 'How warm the engine is'), 'oil_temp');
  enter(control(c(), 'Shift at while cold (RPM)'), '4000');
  enter(control(c(), 'Colour while the engine is cold'), '#378add');
  on().click();
  assert.equal(draft().coldEngine, undefined);
  assert.equal((await save()).coldEngine, undefined);
  assert.equal((await (await fetch('/api/screen')).json()).config.coldEngine, undefined);
});

test('a cold engine whose value the profile does not have, or whose difference is removed', async () => {
  await changeElsewhere({
    values: [...original.values, { key: 'diff1' }], differences: [{ id: 1, a: 'oil_temp', b: 'iat' }],
    coldEngine: { enabled: true, key: '900:Gearbox', below: 50, rpm: 3000, color: '#378ADD' },
  });
  await open(['Shift lights', 'Values and alerts (']);
  const c = () => card('Shift lights');
  assert.ok(c().textContent.includes('so the lights work as usual'));
  enter(control(c(), 'How warm the engine is'), 'diff1');
  assert.ok(!c().textContent.includes('The active profile has no'));

  [...list().querySelectorAll('.item')].at(-1).querySelector('button').click();
  [...list().querySelectorAll('button')].filter((b) => b.textContent === 'Remove').at(-1).click();
  await until(() => hasText(document.body, 'button', 'Cancel'), 'the question');
  const overlay = document.body.querySelector('.overlay');
  assert.ok(overlay.textContent.includes('The cold engine (under Shift lights) looks at it: that is switched off.'));
  assert.ok(!overlay.textContent.includes('from the pages'), 'no page has it');
  press(overlay, 'Remove');
  await until(() => !draft().values.some((v) => v.key === 'diff1'), 'it to go');
  assert.deepEqual(draft().coldEngine, { enabled: false, key: '', below: 50, rpm: 3000, color: '#378ADD' });
  assert.match(bench.toasts.at(-1)[0], /^The cold engine is off now: it looked at /);
  assert.ok(c().textContent.includes('The value it looked at was removed, so this is off.'));
  // It stays off until another one is chosen, also after saving.
  await save();
  control(c(), 'Lower RPM while the engine is cold').click();
  assert.equal(control(c(), 'Lower RPM while the engine is cold').checked, false);
  enter(control(c(), 'How warm the engine is'), 'clt');
  assert.equal(draft().coldEngine.enabled, true);
  assert.equal(draft().coldEngine.below, 50);
});

const shownLights = () => view.querySelector('.page-preview').querySelectorAll('.shift-dot, .shift-band');

test('shift lights: along the top, half a ring or a full one, as dots or as a solid band', async () => {
  await open(['Shift lights']);
  const c = () => card('Shift lights');
  assert.equal(shownLights().length, 0);
  control(c(), 'Shift lights').click();
  const names = () => c().querySelectorAll('.layout-card').map((b) => b.querySelector('.name').textContent);
  assert.deepEqual(names(), ['Top', 'Half ring', 'Full ring']);
  pick('Half ring');
  assert.deepEqual(draft().shiftLight, { enabled: true, rpm: 6500, shape: 'half' });
  assert.equal(shownLights().length, 23);
  press(c(), 'Solid');
  assert.deepEqual(draft().shiftLight, { enabled: true, rpm: 6500, shape: 'half', style: 'solid' });
  assert.equal(view.querySelector('.page-preview').querySelectorAll('.shift-band').length, 23);
  pick('Full ring');
  assert.equal(shownLights().length, 45);
  assert.ok(c().textContent.includes('Green from 5200'));
  assert.deepEqual((await save()).shiftLight, { enabled: true, rpm: 6500, shape: 'ring', style: 'solid' });
  assert.equal(savebar().hidden, true, 'the dashboard stores what the page has');

  // Back to how it was: nothing of it stays in the settings.
  pick('Top');
  press(c(), 'Dots');
  assert.deepEqual((await save()).shiftLight, { enabled: true, rpm: 6500 });
});

test('shift lights without an RPM in the profile say so', async () => {
  const catalog = await (await fetch('/api/catalog')).json();
  catalog.channels.find((c) => c.id === 'rpm').mapped = false;
  await bench.open(display, { catalog: { get: async () => catalog } });
  control(card('Shift lights'), 'Shift lights').click();
  assert.ok(card('Shift lights').textContent.includes('The active profile has no RPM, so the shift lights stay off.'));
});

const gif = (colors) => new File([makeGif({
  width: 8, height: 8, palette: [[0, 0, 0], [255, 0, 0], [0, 255, 0], [0, 0, 255]],
  frames: colors.map((c) => ({ indices: new Array(64).fill(c), delay: 10 })),
})], 'spin.gif');
function photo(width, height) {
  const file = new File([new Uint8Array(100)], 'car.jpg');
  file.picture = { width, height };
  return file;
}

// Picks `file` with the file input of `root`, as the browser's file dialog does.
function choose(root, file) {
  const input = root.querySelectorAll('input').find((i) => i.type === 'file');
  input.files = file ? [file] : [];
  input.fire('change');
}
const UPLOAD = 'Upload to the dashboard';
const converted = (root) => until(() => hasText(root, 'button', UPLOAD) && !byText(root, 'button', UPLOAD).disabled, 'the picture to be converted');
const startup = () => card('Startup screen');

test('the needles can swing at the start: off until it is chosen, also without a startup screen', async () => {
  await open(['Startup screen']);
  const toggle = () => control(startup(), 'Needle sweep');
  assert.equal(toggle().checked, false);
  toggle().checked = true;
  toggle().fire('change');
  press(startup(), 'Off');
  assert.equal(startup().querySelector('summary').textContent, 'Startup screen: off, needle sweep');
  assert.deepEqual((await save()).startup, { animation: 'off', seconds: 3, sweep: true });
  toggle().checked = false;
  toggle().fire('change');
  assert.deepEqual((await save()).startup, { animation: 'off', seconds: 3 });
});

test('the progress of an upload changes the button, not the card', async () => {
  await open(['Startup screen']);
  press(startup(), 'Your own');
  await until(() => hasText(startup(), 'p', /^No picture on the dashboard yet\./));
  choose(startup(), gif([1, 2]));
  await converted(startup());
  let shown;
  dash.answers['PUT /api/startup/custom'] = () => {
    const button = byText(startup(), 'button', /^Uploading/);
    shown = [button.textContent, startup().querySelector('canvas')];
    return { status: 500, json: { error: 'Enough.' } };
  };
  press(startup(), UPLOAD);
  const canvas = startup().querySelector('canvas');
  await until(() => hasText(startup(), 'p', 'Enough.'));
  assert.deepEqual(shown, ['Uploading… 50 %', canvas]);
});

test('startup screen: an animal, how long, or none', async () => {
  await open(['Startup screen']);
  const title = () => startup().querySelector('summary').textContent;
  assert.equal(title(), 'Startup screen: raccoon, 3 s');
  await until(() => startup().querySelector('canvas').getContext('2d').calls.filter(([f]) => f === 'drawImage').length > 1, 'the animation to move');
  press(startup(), 'Cat');
  enter(control(startup(), 'How long, in seconds'), 1);
  assert.deepEqual(draft().startup, { animation: 'cat', seconds: 1 });
  assert.ok(hasText(startup(), 'span', 'At most 1 second'));
  press(startup(), 'Off');
  assert.equal(title(), 'Startup screen: off');
  assert.equal(startup().querySelector('canvas'), null);

  const failed = 'The animation could not be loaded from the dashboard.';
  dash.answers['GET /api/startup/monkey'] = { status: 500 };
  press(startup(), 'Monkey');
  await until(() => hasText(startup(), 'div', failed));
  delete dash.answers['GET /api/startup/monkey'];
  press(startup(), 'Cat');
  press(startup(), 'Monkey');
  await until(() => startup().querySelector('canvas').width > 1, 'it to be fetched again');
  assert.equal(dash.asked('GET /api/startup/monkey').length, 2);
});

test('what a converted picture is, in words', () => {
  const screen = { w: 466, h: 466 };
  const gifOf = (extra) => ({ width: 116, height: 116, frameCount: 64, frameMs: 280, ...extra });
  assert.equal(builtSummary(gifOf({ every: 1 }), screen), '116 × 116, 4 × 4 screen pixels per pixel, 64 frames, 17.9 s, then again');
  assert.equal(builtSummary(gifOf({ every: 4 }), screen),
    '116 × 116, 4 × 4 screen pixels per pixel, 64 frames, 17.9 s, then again (1 in 4 frames of the GIF, to make it fit)');
});

test('startup screen: a GIF of your own', async () => {
  await open(['Startup screen']);
  press(startup(), 'Your own');
  await until(() => hasText(startup(), 'p', /^No picture on the dashboard yet\./));
  choose(startup(), null);
  choose(startup(), gif([1, 2]));
  assert.equal(byText(startup(), 'button', UPLOAD).disabled, true);
  await converted(startup());
  assert.ok(hasText(startup(), 'p', /^466 × 466, full sharpness, 2 frames, 0\.2 s, then again · \d+ KB of 2048 KB$/));
  press(startup(), 'Fill the screen');
  assert.ok(hasText(startup(), 'p', 'Converting…'));
  await converted(startup());
  press(startup(), 'Cancel');
  assert.ok(hasText(startup(), 'button', 'Choose a picture or GIF'));

  choose(startup(), gif([1, 2]));
  await converted(startup());
  dash.answers['PUT /api/startup/custom'] = { status: 507, json: { error: 'Not enough room.' } };
  press(startup(), UPLOAD);
  await until(() => hasText(startup(), 'p', 'Not enough room.'));
  delete dash.answers['PUT /api/startup/custom'];
  press(startup(), UPLOAD);
  await bench.toasted('Uploaded. Save to use it at the next start.');
  await until(() => hasText(startup(), 'p', /^On the dashboard: 466 × 466/));
  await save();

  await until(() => hasText(startup(), 'button', 'Choose another'));
  choose(startup(), gif([3]));
  await converted(startup());
  assert.ok(hasText(startup(), 'p', /a still picture/));
  press(startup(), UPLOAD);
  await bench.toasted('Uploaded. The dashboard shows it at the next start.');
  await until(() => hasText(startup(), 'button', 'Choose another'));

  press(startup(), 'Remove');
  press(await bench.dialog(), 'Cancel');
  await wait(5);
  dash.answers['DELETE /api/startup/custom'] = { status: 500, json: { error: 'Busy.' } };
  press(startup(), 'Remove');
  const question = await bench.dialog();
  assert.ok(question.textContent.includes('It is the startup screen now'));
  press(question, 'Remove');
  await bench.toasted('Busy.');
  delete dash.answers['DELETE /api/startup/custom'];
  press(startup(), 'Remove');
  press(await bench.dialog(), 'Remove');
  await until(() => hasText(startup(), 'p', /^No picture on the dashboard yet\./));
});

test('startup screen: a photo, a file that is none, and a dashboard that does not answer', async () => {
  await open(['Startup screen']);
  dash.answers['GET /api/startup/custom'] = { status: 500 };
  press(startup(), 'Your own');
  await until(() => hasText(startup(), 'p', 'The dashboard could not be reached.'));
  choose(startup(), photo(2000, 1000));
  await converted(startup());
  assert.ok(hasText(startup(), 'div', 'New: car.jpg'));
  press(startup(), 'Cancel');
  choose(startup(), new File(['hello'], 'notes.txt'));
  await until(() => hasText(startup(), 'p', 'This file is not a picture the browser can read. Use a JPG, PNG, WebP or GIF.'));
  press(startup(), 'Cancel');
  choose(startup(), new File(['GIF89a and nothing more'], 'broken.gif'));
  await until(() => startup().querySelector('.warn-text'));
});

// ---- background and colours --------------------------------------------------------------------------

const look = () => card('Background and colours');
const background = (page = 0) => draft().pages[page].background;
const drawn = (canvas) => canvas.getContext('2d').calls.filter(([f]) => f === 'drawImage').length;

test('colours of every page', async () => {
  await open(['Background and colours']);
  enter(control(look(), 'Background'), '#112233');
  enter(control(look(), 'Numbers'), '#ffee00');
  assert.equal(draft().theme.background, '#112233');
  assert.equal(draft().theme.value, '#FFEE00');
  press(look(), 'Default colours');
  assert.equal(draft().theme.background, '#000000');
  assert.equal(control(look(), 'Numbers').value, '#ffffff');
});

test('an animal walks over the page, in a size, and does what is asked', async () => {
  await open(['Background and colours']);
  press(look(), 'Cat');
  assert.deepEqual(background(), { animal: 'cat' });
  await until(() => drawn(look().querySelector('.screen-bg')) > 3, 'the cat to walk');
  assert.equal(dash.asked('GET /api/critters/cat').length, 1, 'one request for both previews');
  for (const what of ['Laser dot', 'High RPM', 'Shift lights', 'Idling']) press(look(), what);
  const size = control(look(), 'Animal size');
  size.value = '5';
  size.fire('input');
  assert.ok(hasText(look(), 'span', 'Size: Huge'));
  size.fire('change');
  assert.deepEqual(background(), { animal: 'cat', animalSize: 5 });

  press(look(), 'Use this background on every page');
  assert.deepEqual(background(1), { animal: 'cat', animalSize: 5 });
  assert.equal(byText(look(), 'button', 'Use this background on every page').disabled, true);
  press(look(), 'Page 2');
  press(look(), 'None');
  assert.equal(background(1), undefined);
  press(look(), 'Use this background on every page');
  assert.equal(background(0), undefined);
});

test('still while driving: on unless turned off, which is asked first, and then stays off', async () => {
  await open(['Background and colours']);
  assert.ok(!hasText(look(), 'h3', 'While driving'));
  press(look(), 'Monkey');
  const still = () => draft().stillWhileDriving;
  const toggle = () => control(look(), 'Still while driving');
  assert.equal(toggle().checked, true, 'on by default');
  assert.equal(still(), undefined, 'as the firmware has it without a setting');

  // Turning it off asks first: whoever does it takes the responsibility.
  toggle().click();
  let dialog = await bench.dialog();
  assert.ok(hasText(dialog, 'p', /entirely at your own risk and responsibility/));
  press(dialog, 'Keep it on');
  await until(() => !document.body.querySelector('.overlay'), 'the question to close');
  assert.equal(toggle().checked, true);
  assert.equal(still(), undefined);
  toggle().click();
  dialog = await bench.dialog();
  press(dialog, 'I accept');
  await until(() => still(), 'it to be off');
  assert.deepEqual(still(), { enabled: false, speed: 10, rpm: 2500 }, 'saved as off, so it stays off');
  assert.equal(toggle().checked, false);
  assert.ok(!hasText(look(), 'span', 'RPM'), 'no limits while it is off');
  assert.deepEqual((await save()).stillWhileDriving, { enabled: false, speed: 10, rpm: 2500 });

  // Back on: no question, and nothing to store.
  toggle().click();
  assert.equal(document.body.querySelector('.overlay'), null);
  assert.equal(still(), undefined);
  enter(control(look(), 'Speed (km/h)'), '400');
  enter(control(look(), 'RPM'), '3000.4');
  assert.deepEqual(still(), { enabled: true, speed: 300, rpm: 3000 });
  enter(control(look(), 'RPM'), 'x');
  assert.equal(control(look(), 'RPM').value, '3000');
  enter(control(look(), 'RPM'), '2500');
  enter(control(look(), 'Speed (km/h)'), '10');
  assert.equal(still(), undefined, 'as the firmware has it by default');
});

test('a GIF or picture as background: upload, darken, share and remove', async () => {
  await open(['Background and colours']);
  const files = () => look().querySelectorAll('.bg-file');
  press(look(), 'GIF');
  await until(() => hasText(look(), 'p', /There are 0 pictures and GIFs on the dashboard, [\d.]+ (KB|MB) free\./));
  choose(look(), gif([1, 2]));
  await converted(look());
  press(look(), UPLOAD);
  await bench.toasted('Uploaded. Save to show it on the screen.');
  assert.deepEqual(background(), { type: 'gif', file: '1' });
  assert.equal(files().length, 1);
  assert.equal(files()[0].querySelector('button').getAttribute('aria-pressed'), 'true');

  const dark = control(look(), 'Darken');
  dark.value = '40';
  dark.fire('input');
  assert.ok(hasText(look(), 'span', 'Darken: 40 %'));
  dark.fire('change');
  assert.equal(background().darken, 40);
  await until(() => drawn(look().querySelector('.screen-bg')) > 2, 'the GIF to play');

  // Page 2 gets a picture: another place on the dashboard.
  press(look(), 'Page 2');
  press(look(), 'Picture');
  await until(() => hasText(look(), 'button', 'Choose a picture'));
  assert.equal(files().length, 0, 'the GIF is not a picture');
  choose(look(), photo(900, 900));
  await converted(look());
  press(look(), UPLOAD);
  await until(() => background(1)?.file === '2');
  press(look(), 'GIF');
  files().find((f) => f.textContent.startsWith('GIF 1')).querySelector('.bg-pick').click();
  assert.deepEqual(background(1), { type: 'gif', file: '1' });

  // No page uses the picture now.
  press(look(), 'Picture');
  const picture = () => files().find((f) => f.textContent.startsWith('Picture 2'));
  press(picture(), 'Remove');
  press(await bench.dialog(), 'Cancel');
  await wait(5);
  dash.answers['DELETE /api/background/2'] = { status: 500, json: { error: 'Busy.' } };
  press(picture(), 'Remove');
  press(await bench.dialog(), 'Remove');
  await bench.toasted('Busy.');
  delete dash.answers['DELETE /api/background/2'];
  press(picture(), 'Remove');
  press(await bench.dialog(), 'Remove');
  await until(() => !picture());
});

test('a GIF that pages use can be removed too: those pages get their colour, saved at once', async () => {
  const anim = (colors) => encodeAnimation({ width: 4, height: 4, frameMs: 100, frames: colors.map((c) => new Array(16).fill(c)) });
  await fetch('/api/background/3', { method: 'PUT', body: anim([0xF800, 0x07E0]), headers: { 'Content-Type': 'application/octet-stream' } });
  const { background: _, ...plain } = original.pages[0];
  await changeElsewhere({
    pages: [{ ...plain, background: { type: 'gif', file: '3', animal: 'cat' } }, plain, { ...plain, background: { type: 'gif', file: '3' } }],
  });
  await open(['Background and colours']);
  const tile = () => [...look().querySelectorAll('.bg-file')].find((f) => f.textContent.startsWith('GIF 3'));
  await until(() => tile(), 'the GIF');
  press(tile(), 'Remove');
  let dialog = await bench.dialog();
  assert.ok(hasText(dialog, 'p', 'Pages 1 and 3 show it. Those pages get the background colour instead. It is deleted from the dashboard.'), dialog.textContent);
  press(dialog, 'Cancel');
  await until(() => !document.body.querySelector('.overlay'), 'the question to close');
  assert.equal(dash.asked('DELETE /api/background/3').length, 0);
  assert.equal(savebar().hidden, true);

  // Another change that is not saved yet stays in the draft, and is not saved with it.
  press(card('Pages'), '+ Add page');
  assert.equal(draft().pages.length, 4);
  press(tile(), 'Remove');
  dialog = await bench.dialog();
  press(dialog, 'Remove');
  await until(() => !tile(), 'the GIF to go');
  assert.equal(dash.asked('DELETE /api/background/3').length, 1);
  const pages = saved().pages;
  assert.equal(pages.length, 3, 'only the pages that showed it');
  assert.deepEqual([pages[0].background, pages[2].background], [{ animal: 'cat' }, undefined], 'the animal stays');
  assert.deepEqual([background(0), background(2), draft().pages.length], [{ animal: 'cat' }, undefined, 4]);
  assert.equal(byText(look(), 'button', 'GIF').getAttribute('aria-pressed'), 'true', 'the list that was looked at stays');
  assert.equal(savebar().hidden, false, 'the new page is still to be saved');
  assert.ok(!hasText(view, 'p', /changed somewhere else/) && !hasText(view, 'div', /changed somewhere else/), 'no question about a change elsewhere');
});

test('a picture between the values: choose, upload, count it as in use, and remove', async () => {
  const { background: _, ...plain } = original.pages[0];
  const own = { ...plain, layout: 'custom', custom: { mode: 'free', w: 466, h: 466, items: [{ type: 'value', key: 'rpm', x: 100, y: 20, w: 200, h: 80 }] } };
  await changeElsewhere({ pages: [own, plain] });
  const before = (await (await fetch('/api/background')).json()).files.map((f) => f.id);
  await open(['Background and colours']);
  const chip = () => byText(view, 'button', '+ Picture');
  await until(chip, 'the editor');
  chip().fire('keydown', { key: 'Enter' });
  press(await bench.dialog(), 'Cancel');
  await wait(5);
  assert.equal(savebar().hidden, true, 'none without a picture');

  chip().fire('keydown', { key: 'Enter' });
  choose(await bench.dialog(), photo(600, 300));
  await until(() => !document.body.querySelector('.overlay'), 'the upload');
  const item = () => draft().pages[0].custom.items[1];
  const { file } = item();
  assert.ok(item().type === 'picture' && !before.includes(file));
  const there = (await (await fetch('/api/background')).json()).files.find((f) => f.id === file);
  assert.deepEqual([there.width, there.height, there.frames], [item().w, item().w / 2, 1], 'made for its place');
  await save();
  assert.equal(saved().pages[0].custom.items[1].file, file);

  // The next upload does not take its place, and removing it says who has it.
  press(look(), 'Page 2');
  press(look(), 'Picture');
  await until(() => hasText(look(), 'button', 'Choose a picture'));
  const tile = () => [...look().querySelectorAll('.bg-file')].find((f) => f.textContent.startsWith(`Picture ${file}`));
  await until(tile, 'its tile');
  press(tile(), 'Remove');
  const dialog = await bench.dialog();
  assert.ok(hasText(dialog, 'p', 'Page 1 has it between the values: it is taken off. It is deleted from the dashboard.'), dialog.textContent);
  press(dialog, 'Remove');
  await until(() => !tile(), 'the picture to go');
  assert.deepEqual(saved().pages[0].custom.items.map((it) => it.type), ['value']);
  assert.ok(!(await (await fetch('/api/background')).json()).files.some((f) => f.id === file));
});

test('colour, pictures and GIFs are tabs to look at; the small previews get the first frame only', async () => {
  for (const id of ['1', '2']) forgetBackgroundFile(id);  // what other tests had the previews load
  const anim = (colors) => encodeAnimation({ width: 4, height: 4, frameMs: 100, frames: colors.map((c) => new Array(16).fill(c)) });
  const put = (id, bytes) => fetch(`/api/background/${id}`, { method: 'PUT', body: bytes, headers: { 'Content-Type': 'application/octet-stream' } });
  await put('1', anim([0xF800, 0x07E0, 0x001F]));  // a GIF
  await put('2', anim([0xFFFF]));                  // a picture
  // Saved as a GIF before Picture and GIF were lists: it opens with the pictures, where its file is.
  await changeElsewhere({ pages: [{ ...original.pages[0], background: { type: 'gif', file: '2' } }, ...original.pages.slice(1)] });
  await open(['Background and colours']);
  const tiles = () => [...look().querySelectorAll('.bg-file')].map((f) => {
    const pick = f.querySelector('.bg-pick');
    return [pick.textContent.trim(), pick.getAttribute('aria-pressed')];
  });
  await until(() => tiles().length === 1, 'the pictures');
  assert.deepEqual(tiles(), [['Picture 2', 'true']]);
  assert.equal(byText(look(), 'button', 'Picture').getAttribute('aria-pressed'), 'true');

  press(look(), 'GIF');
  await until(() => hasText(look(), 'button', 'Choose a GIF'));
  assert.deepEqual(tiles(), [['GIF 1', 'false']], 'only the GIFs, and none is chosen');
  press(look(), 'Colour');
  assert.deepEqual(tiles(), [['Colour', 'false']], 'the colour, not chosen');
  assert.ok(hasText(look(), 'p', /^The page shows a picture\./));
  press(look(), 'Picture');
  press(look(), 'GIF');
  assert.equal(savebar().hidden, true, 'looking at a tab changes nothing');

  // The small previews: the first frame only. The whole file of the page (to move) after the list
  // and the first frames of the small previews that are there.
  await until(() => dash.asked('GET /api/background/2').some((r) => !r.path.includes('?')), 'the whole file of the page');
  const paths = dash.requests.map((r) => r.path).filter((p) => p.startsWith('/api/background'));
  assert.ok(paths.includes('/api/background/1?first=1') && paths.includes('/api/background/2?first=1'), paths.join(' '));
  assert.ok(!paths.includes('/api/background/1'), 'no whole GIF for a small preview');
  const whole = paths.indexOf('/api/background/2');
  assert.ok(whole > paths.indexOf('/api/background') && whole > paths.indexOf('/api/background/2?first=1'), paths.join(' '));
  const first = await (await fetch('/api/background/1?first=1')).arrayBuffer();
  assert.equal(decodeAnimation(new Uint8Array(first)).frameCount, 1);

  // Choosing in a list changes the page, with the kind of what was chosen.
  files1().click();
  assert.deepEqual(background(), { type: 'gif', file: '1' });
  assert.equal(savebar().hidden, false);
  press(look(), 'Colour');
  assert.deepEqual(background(), { type: 'gif', file: '1' }, 'still the GIF');
  assert.ok(hasText(look(), 'p', /^The page shows a GIF\./));
  look().querySelector('.bg-pick').click();
  assert.equal(background(), undefined);
  assert.deepEqual(tiles(), [['Colour', 'true']]);
  press(look(), 'Picture');
  assert.equal(background(), undefined, 'still the colour');
  assert.equal(byText(look(), 'button', 'Picture').getAttribute('aria-pressed'), 'true');
  press(look(), 'Colour');
  assert.equal(background(), undefined);
});

test('the tab that is looked at is that of one page; the colour to choose follows the theme', async () => {
  forgetBackgroundFile('1');
  await fetch('/api/background/1', {
    method: 'PUT', headers: { 'Content-Type': 'application/octet-stream' },
    body: encodeAnimation({ width: 4, height: 4, frameMs: 100, frames: [new Array(16).fill(0xF800), new Array(16).fill(0x001F)] }),
  });
  const { background: _, ...plain } = original.pages[0];
  const gif = { ...plain, background: { type: 'gif', file: '1', darken: 20, animal: 'cat' } };
  await changeElsewhere({ pages: [gif, gif] });
  await open(['Background and colours']);
  const tab = () => look().querySelector('[data-keep="bg-type"]').querySelector('[aria-pressed="true"]').textContent.trim();
  assert.equal(tab(), 'GIF');
  press(look(), 'Colour');
  assert.equal(tab(), 'Colour');

  // Another page, chosen in the list of pages: it opens with its own background. So does the first
  // one when it is shown again, also when chosen in this card.
  const pick = (i) => [...card('Pages').querySelectorAll('.item')][i].querySelector('button').click();
  pick(1);
  assert.equal(tab(), 'GIF');
  pick(0);
  assert.equal(tab(), 'GIF');
  press(look(), 'Colour');
  press(look(), 'Page 2');
  assert.equal(tab(), 'GIF');
  assert.equal(savebar().hidden, true, 'nothing to save');

  press(look(), 'Colour');
  enter(control(look(), 'Background'), '#123456');
  assert.equal(look().querySelector('.bg-thumb').style.background, '#123456');
  look().querySelector('.bg-pick').click();
  assert.deepEqual(draft().pages[1].background, { animal: 'cat' }, 'the animal stays');
  assert.deepEqual(draft().pages[0].background, gif.background, 'the other page too');
});
const files1 = () => [...look().querySelectorAll('.bg-pick')].find((b) => b.textContent.trim() === 'GIF 1');

test('another page: the small previews at once, and a whole GIF no longer needed is stopped', async () => {
  for (const id of ['3', '4']) forgetBackgroundFile(id);  // what other tests had the previews load
  const anim = (colors) => encodeAnimation({ width: 4, height: 4, frameMs: 100, frames: colors.map((c) => new Array(16).fill(c)) });
  const put = (id, bytes) => fetch(`/api/background/${id}`, { method: 'PUT', body: bytes, headers: { 'Content-Type': 'application/octet-stream' } });
  await put('3', anim([0xF800, 0x07E0]));
  await put('4', anim([0x001F, 0xFFFF]));
  const { background: _, ...plain } = original.pages[0];
  const gifPage = (file) => ({ ...plain, background: { type: 'gif', file } });
  await changeElsewhere({ pages: [plain, gifPage('3'), gifPage('4')] });
  // A whole file takes seconds on the dashboard: here until `release`.
  let release;
  const gate = new Promise((r) => { release = r; });
  dash.answers['GET /api/background/3'] = (r) => (r.path.includes('?') ? undefined : gate.then(() => undefined));
  try {
    await open(['Background and colours']);
    const tilesDrawn = () => [...look().querySelectorAll('canvas.bg-thumb')].every((c) => drawn(c) > 0);
    const pageButton = (n) => byText(look().querySelector('[data-keep="bg-page"]'), 'button', `Page ${n}`);
    pageButton(2).click();
    await until(() => dash.requests.some((r) => r.path === '/api/background/3'), 'the whole GIF of page 2');
    await until(() => look().querySelectorAll('canvas.bg-thumb').length >= 2 && tilesDrawn(), 'the small previews while it comes');

    pageButton(3).click();
    await until(() => look().querySelectorAll('canvas.bg-thumb').length >= 2 && tilesDrawn(), 'the small previews of page 3');
    const whole3 = dash.requests.find((r) => r.path === '/api/background/3');
    assert.equal(whole3.signal.aborted, true, 'page 2 is not shown any more');
    await until(() => dash.requests.some((r) => r.path === '/api/background/4'), 'the whole GIF of page 3');
  } finally {
    release();
    delete dash.answers['GET /api/background/3'];
  }
});

test('an upload goes to a place no page uses, also with more than four; a list that cannot be read', async () => {
  const of = (file) => ({ ...original.pages[0], background: { type: 'picture', file } });
  await changeElsewhere({ pages: [original.pages[0], of('1'), of('2'), of('3'), of('4'), of('6')] });
  dash.answers['GET /api/background'] = { status: 500 };
  await open(['Background and colours']);
  press(look(), 'Picture');
  await until(() => hasText(look(), 'p', 'The pictures on the dashboard could not be listed.'));
  delete dash.answers['GET /api/background'];
  choose(look(), photo(100, 100));
  await converted(look());
  press(look(), UPLOAD);
  await bench.toasted('Uploaded. Save to show it on the screen.');
  assert.equal(dash.asked('PUT /api/background/5').length, 1);
  assert.deepEqual(background(0), { type: 'picture', file: '5' });
  await fetch('/api/background/5', { method: 'DELETE' });
});

// ---- screen ------------------------------------------------------------------------------------------

test('brightness and rotation go to the dashboard at once, the rest is saved', async () => {
  await open(['Screen']);
  const c = () => card('Screen');
  const bright = control(c(), 'Brightness');
  for (const v of ['255', '128']) {
    bright.value = v;
    bright.fire('input');
  }
  assert.ok(hasText(c(), 'span', 'Brightness: 50%'));
  await until(() => dash.asked('PUT /api/device').length);
  assert.deepEqual(dash.asked('PUT /api/device').map((r) => r.body), [{ brightness: 128 }], 'one request for the whole slide');
  press(c(), '90°');
  await until(() => byText(c(), 'button', '90°').getAttribute('aria-pressed') === 'true');
  assert.equal(savebar().hidden, true);

  const refresh = control(c(), 'Refresh speed');
  refresh.value = '10';
  refresh.fire('input');
  assert.ok(hasText(c(), 'div', 'Every frame (30 to 60 times per second), no averaging'));
  assert.equal((await save()).refresh, 10);

  const busy = () => bench.toasts.filter(([t]) => t === 'Busy.').length;
  dash.answers['PUT /api/device'] = { status: 500, json: { error: 'Busy.' } };
  press(c(), '0°');
  await until(() => busy() === 1);
  control(c(), 'Brightness').fire('input');
  await until(() => busy() === 2);
});

test('dimming a hot display is off, and only asks for a limit once it is on', async () => {
  await open(['Screen']);
  const c = () => card('Screen');
  const hot = () => control(c(), 'Dim the screen when the display gets too hot');
  assert.equal(hot().checked, false);
  const limits = () => c().querySelectorAll('[aria-label]').filter((el) => el.getAttribute('aria-label') === 'Too hot from');
  assert.equal(limits().length, 0);
  hot().checked = true;
  hot().fire('change');
  await until(() => limits().length);
  assert.deepEqual(dash.asked('PUT /api/device').at(-1).body, { hot: { dim: true } });
  assert.ok(hasText(c(), 'span', 'Too hot from 80 °C'));
  const limit = control(c(), 'Too hot from');
  for (const v of ['85', '90']) {
    limit.value = v;
    limit.fire('input');
  }
  await until(() => dash.asked('PUT /api/device').length === 2);
  assert.deepEqual(dash.asked('PUT /api/device').at(-1).body, { hot: { limitC: 90 } }, 'one request for the whole slide');
  assert.equal(savebar().hidden, true);
  dash.answers['PUT /api/device'] = { status: 500, json: { error: 'Not saved.' } };
  hot().checked = false;
  hot().fire('change');
  await until(() => bench.toasts.some(([t]) => t === 'Not saved.'));
  assert.equal(hot().checked, true, 'as it is on the dashboard');
});

test('the touch screen is turned off and on at once; a refusal shows the switch as it is', async () => {
  await open(['Screen']);
  const c = () => card('Screen');
  const touch = () => control(c(), 'Touch screen');
  assert.equal(touch().checked, true);
  assert.ok(hasText(c(), 'div', /Tap twice for what a click on the knob does/));
  touch().click();
  await until(() => dash.asked('PUT /api/device').length);
  assert.deepEqual(dash.asked('PUT /api/device').map((r) => r.body), [{ touch: false }]);
  assert.equal(savebar().hidden, true, 'nothing to save');
  await until(async () => (await (await fetch('/api/device')).json()).touch === false, 'the dashboard to have it');

  dash.answers['PUT /api/device'] = { status: 500, json: { error: 'Busy.' } };
  touch().click();
  await bench.toasted('Busy.');
  await until(() => touch().checked === false);
});

// ---- the motion sensor ---------------------------------------------------------------------------

const motion = (change) => fetch('/__motion', { method: 'POST', body: JSON.stringify(change), headers: JSON_TYPE });
const deviceMotion = async () => (await (await fetch('/api/device')).json()).motion;

test('the motion sensor is levelled after a question, and why not when it cannot be', async () => {
  await motion({ levelled: false, problem: 'The dashboard moves. Try again.' });
  await open(['Motion sensor']);
  const c = () => card('Motion sensor');
  const level = async () => {
    press(c(), /^Level/);
    press(await bench.dialog(), 'Level now');
  };
  assert.ok(hasText(c(), 'p', /^Not levelled yet/));
  await level();
  await until(() => hasText(c(), 'div', 'The dashboard moves. Try again.'), 'the reason');
  assert.equal((await deviceMotion()).levelled, false);

  await motion({ problem: '' });
  await level();
  await bench.toasted('Levelled.');
  assert.ok(hasText(c(), 'p', /^The sensor is levelled/));
  assert.ok(!hasText(c(), 'div', 'The dashboard moves. Try again.'));
  assert.equal((await deviceMotion()).levelled, true);
  assert.equal(savebar().hidden, true, 'nothing to save');
});

test('how the screen is turned and the filter of the motion sensor are saved at once', async () => {
  await open(['Motion sensor']);
  const c = () => card('Motion sensor');
  const turn = () => control(c(), 'Screen turned (degrees)');
  enter(turn(), '-20');
  await until(async () => (await deviceMotion()).turn === -20);
  press(c(), 'Quick');
  await until(async () => (await deviceMotion()).filter === 'quick');
  assert.deepEqual(dash.asked('PUT /api/device').map((r) => r.body), [{ motion: { turn: -20 } }, { motion: { filter: 'quick' } }]);
  for (const wrong of ['200', '', 'x']) {
    enter(turn(), wrong);
    assert.equal(turn().value, '-20');
  }
  await motion({ turn: 0, filter: 'calm' });
});

test('without a motion sensor its card says so; older software has no such card', async () => {
  await motion({ sensor: false });
  await open(['Motion sensor']);
  assert.ok(hasText(card('Motion sensor'), 'p', /does not answer/));
  assert.equal(byText(card('Motion sensor'), 'button', /^Level/).disabled, true);
  await motion({ sensor: true });
  bench.leave();
  dash.answers['GET /api/device'] = { json: { brightness: 200, rotation: 0, touch: true } };
  await open();
  assert.equal(card('Motion sensor'), undefined);
});
