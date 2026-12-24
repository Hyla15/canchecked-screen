// The building blocks of the web page (web/js/ui.js), and the drafts it keeps (web/js/store.js).

import assert from 'node:assert/strict';
import { afterEach, beforeEach, mock, test } from 'node:test';

import { byText, control, enter, hasText, installBrowser, press } from './fake_browser.mjs';
import { clearDraft, loadDraft, saveDraft } from '../../web/js/store.js';
import {
  ask, askText, clear, createSaveBar, debounce, field, fmtBytes, fmtDuration, fmtValue, h, icon, keepRoomForSafeArea, keyboardOnlyByTap, modal,
  passwordInput,
  replace, segmented, svg, switchRow, toast,
} from '../../web/js/ui.js';

let browser;
beforeEach(() => { browser = installBrowser({ page: true }); });
afterEach(() => browser.uninstall());

const overlay = () => document.body.querySelector('.overlay');
const key = (name) => document.activeElement.fire('keydown', { key: name });

// Safari's toolbar changes the safe area at the bottom; the room under the page must not follow it
// down, or the page bounces at its end.
test('the room for the safe area at the bottom only grows', () => {
  keepRoomForSafeArea(document, window);
  const probe = document.body.querySelector('.safe-probe');
  const room = (height) => {
    probe.rect = { left: 0, top: 0, width: 0, height };
    window.fire('resize');
    return document.documentElement.style.getPropertyValue('--safe-bottom-most');
  };
  // The fake browser starts every element at 466 px high.
  assert.deepEqual([0, 34, 600, 0, 34, 599.2, 600.4].map(room), ['466px', '466px', '600px', '600px', '600px', '600px', '601px']);
});

test('h sets properties, attributes, styles and listeners, and skips what is not there', () => {
  const clicks = [];
  const el = h('button', {
    class: 'small danger', style: { width: '3px' }, disabled: false, title: undefined, 'aria-label': 'Go', 'data-x': true, onclick: () => clicks.push(1),
  }, 'a', null, undefined, false, [1, [h('b', null, 'c')]], 0);
  assert.equal(el.className, 'small danger');
  assert.equal(el.style.width, '3px');
  assert.equal(el.disabled, false);
  assert.equal(el.getAttribute('aria-label'), 'Go');
  assert.equal(el.getAttribute('data-x'), '');
  assert.equal(el.textContent, 'a1c0');
  el.click();
  assert.deepEqual(clicks, [1]);
});

test('svg makes elements of the SVG namespace; icon draws a known name', () => {
  const el = svg('g', { x: 1, y: 0, z: null, class: 'k' }, [svg('text', null, 'a'), null], false, 2);
  assert.equal(el.namespaceURI, 'http://www.w3.org/2000/svg');
  assert.equal(el.getAttribute('y'), '0');
  assert.equal(el.getAttribute('z'), null);
  assert.equal(el.textContent, 'a2');
  assert.ok(icon('live').querySelector('path').getAttribute('d'));
  assert.equal(icon('no such icon').querySelector('path').getAttribute('d'), '');
});

test('clear and replace empty an element first', () => {
  const el = h('div', null, 'old', h('i'));
  assert.equal(replace(el, 'new', [h('b', null, '!')]), el);
  assert.equal(el.textContent, 'new!');
  clear(el);
  assert.equal(el.firstChild, null);
});

test('a toast shows for its time', () => {
  mock.timers.enable({ apis: ['setTimeout'] });
  try {
    toast('Saved.', 'ok', 1000);
    const host = document.getElementById('toasts');
    assert.equal(host.querySelector('.toast.ok').textContent, 'Saved.');
    mock.timers.tick(1000);
    assert.equal(host.children.length, 0);
    toast('Over a button');
    host.querySelector('.toast').click();
    assert.equal(host.children.length, 0, 'gone with a tap');
    host.remove();
    toast('nowhere to show it');
  } finally {
    mock.timers.reset();
  }
});

test('ask answers true for the button and false for Cancel, Escape and a tap beside it', async () => {
  const before = h('button', null, 'before');
  document.body.append(before);
  before.focus();

  let answer = ask({ title: 'Delete it?', body: 'It is gone then.', ok: 'Delete', danger: true });
  const dialog = overlay().querySelector('.dialog');
  assert.equal(document.getElementById(dialog.getAttribute('aria-labelledby')).textContent, 'Delete it?');
  assert.equal(document.activeElement.textContent, 'Delete');
  assert.equal(document.activeElement.className, 'danger');
  press(overlay(), 'Delete');
  assert.equal(await answer, true);
  assert.equal(overlay(), null);
  assert.equal(document.activeElement, before, 'the keyboard goes back');

  answer = ask({ title: 'Delete it?', body: h('p', null, 'An element.') });
  press(overlay(), 'Cancel');
  assert.equal(await answer, false);

  answer = ask({ title: 'Delete it?', body: '' });
  key('a');
  assert.ok(overlay());
  key('Escape');
  assert.equal(await answer, false);

  answer = ask({ title: 'Delete it?', body: '', cancel: '' });
  overlay().querySelector('.dialog').fire('click');  // inside: nothing
  assert.ok(overlay());
  assert.equal(overlay().querySelectorAll('button').length, 1);
  overlay().fire('click');
  assert.equal(await answer, false);
  assert.equal(document.listenerCount('keydown'), 0);

  // The phone's Back button opens another tab of the page: the question does not stay over that.
  answer = ask({ title: 'Delete it?', body: '' });
  window.fire('hashchange');
  assert.equal(await answer, false);
  assert.equal(overlay(), null);
});

test('modal gives what its content says; the keyboard goes back only to what is still there', async () => {
  const before = h('button');
  document.body.append(before);
  before.focus();
  const choice = h('button', null, 'A');
  const answer = modal('Pick', 'none', (done) => {
    choice.addEventListener('click', () => done('a'));
    return { body: [choice], focus: () => choice.focus() };
  });
  assert.equal(document.activeElement, choice);
  before.remove();
  press(overlay(), 'A');
  assert.equal(await answer, 'a');
  assert.notEqual(document.activeElement, before);
});

test('on a touch screen nothing opens the keyboard but a tap on the field', async () => {
  const behind = h('input', { type: 'text' });
  document.body.append(behind);
  globalThis.matchMedia = (query) => ({ matches: query === '(pointer: coarse)' });
  try {
    behind.focus();  // what a tap does
    let answer = ask({ title: 'Sure?', body: 'Really.' });
    assert.equal(document.activeElement.textContent, 'OK');
    document.activeElement.click();
    assert.equal(await answer, true);
    assert.notEqual(document.activeElement, behind, 'the keyboard stays closed after the question');
    behind.focus();
    answer = askText({ title: 'Name', label: 'Name', check: () => 'No.' });
    assert.equal(document.activeElement.getAttribute('role'), 'dialog', 'not the field, also not the one behind it');
    byText(document.body, 'button', 'OK').click();
    assert.equal(document.activeElement.tagName, 'DIV', 'also not after a mistake');
    byText(document.body, 'button', 'Cancel').click();
    assert.equal(await answer, null);

    // A browser gives a tap on the text of a label to the control in it, unless that is stopped.
    const input = h('input', { type: 'text' });
    const named = field('Name', h('div', null, input), 'Any name.');
    const stopped = (el) => el.fire('click').defaultPrevented;
    assert.equal(stopped(byText(named, 'div', 'Any name.')), true);
    assert.equal(stopped(byText(named, 'span', 'Name')), true);
    assert.equal(stopped(named), true);
    assert.equal(stopped(input), false);
    delete globalThis.matchMedia;
    assert.equal(stopped(byText(named, 'span', 'Name')), false, 'with a mouse it is handy');
  } finally {
    delete globalThis.matchMedia;
    behind.remove();
  }
});

test('on a touch screen a field loses a focus that did not come from a tap', async () => {
  const field1 = h('input', { type: 'text' });
  const field2 = h('input', { type: 'password' });
  const box = h('input', { type: 'checkbox' });
  document.body.append(field1, field2, box);
  const has = (el) => document.activeElement === el;
  const tap = (el) => {
    el.fire('pointerdown');
    el.fire('pointerup');
    el.focus();
  };
  keyboardOnlyByTap(document);
  field1.focus();
  assert.ok(has(field1), 'with a mouse nothing changes');
  field1.blur();
  globalThis.matchMedia = (query) => ({ matches: query === '(pointer: coarse)' });
  try {
    field1.focus();  // what Safari does by itself
    assert.ok(!has(field1));
    tap(field1);
    assert.ok(has(field1));
    field2.focus();
    assert.ok(has(field2), 'the arrows above the keyboard');
    field2.blur();
    field1.fire('pointerdown');
    box.fire('pointerdown');
    field1.focus();
    assert.ok(!has(field1), 'the last tap was on something else');
    box.focus();
    assert.ok(has(box), 'no keyboard');
    box.blur();

    // Away to another app and back: the cursor is where it was.
    tap(field1);
    mock.timers.enable({ apis: ['Date'], now: Date.now() + 5000 });
    field1.fire('focusout', { relatedTarget: null });
    field1.fire('focusin', { relatedTarget: null });
    assert.ok(has(field1));
    field1.blur();
    field1.focus();
    assert.ok(!has(field1), 'that tap is long ago');
  } finally {
    mock.timers.reset();
    delete globalThis.matchMedia;
    for (const el of [field1, field2, box]) el.remove();
  }
});

test('askText keeps asking until the text is good', async () => {
  const check = (t) => (t.trim() ? '' : 'Give it a name.');
  let answer = askText({ title: 'Name', label: 'Name', value: 'My ECU', hint: 'Any name.', check });
  const input = overlay().querySelector('input');
  assert.equal(document.activeElement, input);
  assert.equal(input.value, 'My ECU');
  enter(input, '  ');
  press(overlay(), 'OK');
  const why = byText(overlay(), 'p', 'Give it a name.');
  assert.equal(why.hidden, false);
  enter(input, ' Megasquirt ');
  key('x');
  key('Enter');
  assert.equal(await answer, 'Megasquirt');

  answer = askText({ title: 'Name', label: 'Name' });
  press(overlay(), 'Cancel');
  assert.equal(await answer, null);

  answer = askText({ title: 'Name', label: 'Name' });
  press(overlay(), 'OK');
  assert.equal(await answer, '', 'without a check anything goes');
});

test('the save bar shows while there is something to save', () => {
  const bar = createSaveBar();
  const el = document.body.querySelector('.savebar');
  assert.equal(el.hidden, true);
  const pressed = [];
  const on = { text: 'Unsaved changes', onDiscard: () => pressed.push('discard'), onSave: () => pressed.push('save') };
  bar.update(true, on);
  assert.equal(el.hidden, false);
  assert.ok(document.body.classList.contains('has-savebar'));
  press(el, 'Discard');
  press(el, 'Save');
  assert.deepEqual(pressed, ['discard', 'save']);
  // A field that says what was typed when it loses the cursor does so between the finger and the click.
  const button = byText(el, 'button', 'Save');
  bar.update(true, { ...on, text: 'More changes' });
  assert.ok(button.isConnected && byText(el, 'button', 'Save') === button, 'the same button');
  assert.ok(hasText(el, 'div', 'More changes'));
  bar.update(true, { ...on, busy: true, saving: true });
  assert.equal(byText(el, 'button', 'Saving…').disabled, true);
  bar.update(false, {});
  assert.equal(el.hidden, true);
  assert.ok(!document.body.classList.contains('has-savebar'));
  bar.update(true, on);
  bar.remove();
  assert.equal(el.isConnected, false);
  assert.ok(!document.body.classList.contains('has-savebar'));
});

test('switchRow, field and segmented', () => {
  const got = [];
  const row = switchRow('Demo', true, (on) => got.push(on), 'Moving values.');
  const box = row.querySelector('input');
  assert.equal(box.checked, true);
  box.click();
  assert.deepEqual(got, [false]);
  assert.ok(row.textContent.includes('Moving values.'));

  const input = h('input');
  assert.equal(field('Name', input, 'A hint').textContent, 'NameA hint');
  assert.equal(field('Name', input).children.length, 2);

  const seg = segmented([{ value: 1, label: 'One' }, { value: 2, label: 'Two' }], 2, (v) => got.push(v), { wrap: true });
  assert.equal(seg.className, 'segmented wrap');
  assert.equal(byText(seg, 'button', 'Two').getAttribute('aria-pressed'), 'true');
  press(seg, 'One');
  assert.deepEqual(got, [false, 1]);
});

test('a password can be shown and hidden', () => {
  const pw = passwordInput({ value: 'secret', maxLength: 63 });
  document.body.append(pw.el);
  assert.equal(pw.input.type, 'password');
  press(pw.el, 'Show');
  assert.equal(pw.input.type, 'text');
  press(pw.el, 'Hide');
  assert.equal(pw.input.type, 'password');
  assert.equal(pw.input.maxLength, 63);
});

test('numbers, sizes and times as text', () => {
  assert.equal(fmtValue(1.005, 1), '1.0');
  assert.equal(fmtValue(-0.01, 1), '0.0');
  assert.equal(fmtValue(-0.01, 0), '0');
  assert.equal(fmtValue(-1.5, 1), '-1.5');
  assert.equal(fmtValue(2, 99), '2.000000');
  assert.equal(fmtValue(2, -1), '2');
  for (const v of [null, undefined, NaN, Infinity]) assert.equal(fmtValue(v, 1), '--');

  assert.equal(fmtBytes(undefined), '?');
  assert.equal(fmtBytes(1023), '1023 B');
  assert.equal(fmtBytes(2048), '2 KB');
  assert.equal(fmtBytes(1.5 * 1024 * 1024), '1.50 MB');

  assert.equal(fmtDuration(-5), '0 s');
  assert.equal(fmtDuration(59.9), '59 s');
  assert.equal(fmtDuration(61), '1 min 1 s');
  assert.equal(fmtDuration(3661), '1 h 1 min');
  assert.equal(fmtDuration(90000), '1 d 1 h');
});

test('debounce runs once, with the last arguments, after the quiet time', () => {
  mock.timers.enable({ apis: ['setTimeout'] });
  try {
    const got = [];
    const fn = debounce((v) => got.push(v), 100);
    fn(1);
    mock.timers.tick(99);
    fn(2);
    mock.timers.tick(99);
    assert.deepEqual(got, []);
    mock.timers.tick(1);
    assert.deepEqual(got, [2]);
    fn(3);
    mock.timers.tick(1000);
    assert.deepEqual(got, [2, 3]);
  } finally {
    mock.timers.reset();
  }
});

test('a draft survives in this tab; without storage the page goes on', () => {
  assert.equal(loadDraft('display'), null);
  assert.equal(saveDraft('display', { a: [1] }), true);
  assert.deepEqual(loadDraft('display'), { a: [1] });
  assert.equal(loadDraft('other'), null);
  clearDraft('display');
  assert.equal(loadDraft('display'), null);
  sessionStorage.setItem('draft.display', '{broken');
  assert.equal(loadDraft('display'), null);

  sessionStorage.blocked = true;
  assert.equal(saveDraft('display', { a: 1 }), false);
  clearDraft('display');
  assert.equal(loadDraft('display'), null);
});

test('control finds a field by its label', () => {
  const el = h('div', null, field('Speed', h('input', { value: '3' })), h('input', { 'aria-label': 'Size', value: '4' }));
  assert.equal(control(el, 'Speed').value, '3');
  assert.equal(control(el, 'Size').value, '4');
});
