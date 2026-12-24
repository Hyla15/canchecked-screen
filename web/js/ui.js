// Small DOM helpers. No framework: pages build their parts with h() and rebuild them when
// their data changes.

export function h(tag, props, ...children) {
  const el = document.createElement(tag);
  if (props) {
    for (const [k, v] of Object.entries(props)) {
      if (v === undefined || v === null || v === false) continue;
      if (k === 'class') el.className = v;
      else if (k === 'style' && typeof v === 'object') Object.assign(el.style, v);
      else if (k.startsWith('on') && typeof v === 'function') el.addEventListener(k.slice(2).toLowerCase(), v);
      else if (k in el && k !== 'list' && k !== 'form') el[k] = v;
      else el.setAttribute(k, v === true ? '' : v);
    }
  }
  append(el, children);
  return el;
}

function append(el, children) {
  for (const c of children) {
    if (c === null || c === undefined || c === false) continue;
    if (Array.isArray(c)) append(el, c);
    else el.append(c instanceof Node ? c : String(c));
  }
}

export function clear(el) {
  while (el.firstChild) el.removeChild(el.firstChild);
  return el;
}

export function replace(el, ...children) {
  clear(el);
  append(el, children);
  return el;
}

const SVG_NS = 'http://www.w3.org/2000/svg';

export function svg(tag, attrs, ...children) {
  const el = document.createElementNS(SVG_NS, tag);
  for (const [k, v] of Object.entries(attrs || {})) {
    if (v === undefined || v === null) continue;
    if (k === 'style') el.style.cssText = v;  // the page's security policy blocks the attribute
    else el.setAttribute(k, v);
  }
  for (const c of children.flat()) {
    if (c === null || c === undefined || c === false) continue;
    el.append(c instanceof Node ? c : String(c));
  }
  return el;
}

export function toast(message, kind = 'info', ms = 3500) {
  const host = document.getElementById('toasts');
  if (!host) return;
  // It can lie over a button: a tap takes it away.
  const t = h('div', { class: `toast ${kind}`, role: 'status', onclick: () => t.remove() }, message);
  host.append(t);
  setTimeout(() => t.remove(), ms);
}

const touchScreen = () => typeof matchMedia === 'function' && matchMedia('(pointer: coarse)').matches;

// Whether the keyboard (or a list to pick from) opens when `el` gets the focus on a phone.
export function opensKeyboard(el) {
  return !!el && (el.tagName === 'TEXTAREA' || el.tagName === 'SELECT' ||
    (el.tagName === 'INPUT' && !['checkbox', 'radio', 'range', 'color', 'file', 'button'].includes(el.type)));
}

// Puts the focus on `el`. On a touch screen not on something to type in: that opens the keyboard,
// and there it only opens for a tap on the field itself. Returns whether `el` got it.
export function focusOn(el) {
  if (opensKeyboard(el) && touchScreen()) return false;
  el.focus();
  return true;
}

// The same rule for the browser, which can put the cursor in a field by itself, as in a form it
// takes for a login. On a touch screen a field only keeps the focus after a tap on it, from
// another field (the arrows above the keyboard), or when the browser was away for a moment.
export function keyboardOnlyByTap(doc) {
  const kTapMs = 1000;
  let tap = { on: null, at: 0 };
  let left = null;  // the field the cursor was in when the browser went away
  for (const type of ['pointerdown', 'pointerup', 'click']) {
    doc.addEventListener(type, (e) => { tap = { on: e.target, at: Date.now() }; }, true);
  }
  doc.addEventListener('focusout', (e) => { left = doc.activeElement === e.target ? e.target : null; });
  doc.addEventListener('focusin', (e) => {
    const el = e.target;
    if (!opensKeyboard(el) || !touchScreen() || opensKeyboard(e.relatedTarget) || el === left) return;
    if (el !== tap.on || Date.now() - tap.at > kTapMs) el.blur();
  });
}

// Safari on an iPhone changes the safe area at the bottom of the screen
// (env(safe-area-inset-bottom)) as its toolbar comes and goes. The room under the page followed
// it, so at the end of the page the page got shorter and longer by turns, Safari's toolbar came
// and went with it, and the page bounced a few times. The room follows the largest safe area seen
// instead (--safe-bottom-most, app.css): it only ever grows, once. Returns the check, for tests.
export function keepRoomForSafeArea(doc, win) {
  const probe = h('div', { class: 'safe-probe', 'aria-hidden': 'true' });
  doc.body.append(probe);
  let most = 0;
  const check = () => {
    const now = Math.ceil(probe.getBoundingClientRect().height);
    if (now <= most) return;
    most = now;
    doc.documentElement.style.setProperty('--safe-bottom-most', `${now}px`);
  };
  check();
  win.addEventListener('resize', check);
  if (win.visualViewport) win.visualViewport.addEventListener('resize', check);
  return check;
}

// Dialogs name themselves by their title, so a screen reader reads it when one opens.
let dialogCount = 0;
function dialog(title, ...children) {
  const titleId = `dialog-title-${++dialogCount}`;
  return h('div', { class: 'dialog', role: 'dialog', tabindex: '-1', 'aria-modal': 'true', 'aria-labelledby': titleId },
    h('h2', { id: titleId }, title), ...children);
}

// A modal dialog. `content(done)` returns { body: [elements], focus() (puts the keyboard in it),
// onKey(event) (optional) }. Resolves to what done() is called with; Escape, a tap beside the
// dialog or another tab of the page (the phone's Back button) give `dismissed`. The focus goes back where it was (focusOn).
export function modal(title, dismissed, content) {
  return new Promise((resolve) => {
    const before = document.activeElement;
    const done = (v) => {
      overlay.remove();
      document.removeEventListener('keydown', onKey);
      window.removeEventListener('hashchange', leave);
      if (before && before.isConnected) focusOn(before);
      resolve(v);
    };
    const leave = () => done(dismissed);
    const c = content(done);
    const onKey = (e) => {
      if (e.key === 'Escape') done(dismissed);
      else if (c.onKey) c.onKey(e);
    };
    const box = dialog(title, ...c.body);
    const overlay = h('div', { class: 'overlay', onclick: (e) => { if (e.target === overlay) done(dismissed); } }, box);
    document.addEventListener('keydown', onKey);
    window.addEventListener('hashchange', leave);
    document.body.append(overlay);
    c.focus();
    // Never left on a field behind the dialog, where a phone would keep its keyboard open.
    if (!box.contains(document.activeElement)) box.focus();
  });
}

// A modal question. Resolves to true (ok) or false.
export function ask({ title, body, ok = 'OK', cancel = 'Cancel', danger = false }) {
  return modal(title, false, (done) => {
    const okBtn = h('button', { class: danger ? 'danger' : 'primary', onclick: () => done(true) }, ok);
    return {
      body: [
        typeof body === 'string' ? h('p', { class: 'muted' }, body) : body,
        h('div', { class: 'row' }, cancel ? h('button', { onclick: () => done(false) }, cancel) : null, okBtn),
      ],
      focus: () => okBtn.focus(),
    };
  });
}

// A modal question with a text field. Resolves to the text, or null. `check(text)` returns
// a message that keeps the dialog open, or ''.
export function askText({ title, label, value = '', ok = 'OK', hint = '', check = () => '' }) {
  return modal(title, null, (done) => {
    const input = h('input', { type: 'text', value, autocapitalize: 'off', spellcheck: false });
    const msg = h('p', { class: 'small', style: { color: 'var(--danger)' }, hidden: true });
    const submit = () => {
      const why = check(input.value);
      if (why) {
        msg.textContent = why;
        msg.hidden = false;
        focusOn(input);
        return;
      }
      done(input.value.trim());
    };
    return {
      body: [
        field(label, input, hint || null),
        msg,
        h('div', { class: 'row' },
          h('button', { onclick: () => done(null) }, 'Cancel'),
          h('button', { class: 'primary', onclick: submit }, ok)),
      ],
      focus: () => {
        if (focusOn(input)) input.select();
      },
      onKey: (e) => { if (e.key === 'Enter' && document.activeElement === input) submit(); },
    };
  });
}

/**
 * For what is drawn again after a change: when a tap on a button is what ended the typing in a field, the change comes before
 * the click, and the click is lost when that button is made again in between. `after(fn)` waits for it then, and also for the
 * next field when the tap was on that one; otherwise it runs `fn` at once. `stop()`: the page is left.
 */
export function createPressWatch() {
  let ends = false;  // the press that begins now is what ends the typing
  let waiting = [];
  const run = () => { for (const fn of waiting.splice(0)) fn(); };
  const soon = () => setTimeout(() => { if (!opensKeyboard(document.activeElement)) run(); }, 0);
  const on = {
    mousedown: () => { ends = true; setTimeout(() => { ends = false; }, 0); },
    mouseup: soon,
    focusout: () => { if (!ends) soon(); },
  };
  for (const [type, fn] of Object.entries(on)) window.addEventListener(type, fn, true);
  return {
    after(fn) {
      if (ends) {
        waiting.push(fn);
        return;
      }
      run();
      fn();
    },
    stop() {
      for (const [type, fn] of Object.entries(on)) window.removeEventListener(type, fn, true);
      waiting = [];
    },
  };
}

// The bar at the bottom of the window while a page has unsaved changes. update() shows or hides
// it; remove() when the page goes.
export function createSaveBar() {
  // The buttons are made once: the tap on Save is what ends the typing in a field, and the change that this gives must not put
  // another button under the finger.
  let now = {};
  const text = h('div', { class: 'grow' });
  const discard = h('button', { onclick: () => now.onDiscard() }, 'Discard');
  const save = h('button', { class: 'primary', onclick: () => now.onSave() }, 'Save');
  const bar = h('div', { class: 'savebar', hidden: true }, text, discard, save);
  document.body.append(bar);
  return {
    // `text` ("Unsaved changes"); the buttons are off while `busy`; "Saving…" while `saving`.
    update(show, options) {
      bar.hidden = !show;
      document.body.classList.toggle('has-savebar', show);
      if (!show) return;
      now = options;
      text.textContent = now.text;
      save.textContent = now.saving ? 'Saving…' : 'Save';
      discard.disabled = save.disabled = !!now.busy;
    },
    remove() {
      bar.remove();
      document.body.classList.remove('has-savebar');
    },
  };
}

// A field for a number that can be refused. `set(text)` answers whether it took what was typed; when it did not, the field
// says so with `allowed` ("a number", "0 to 60") and what still counts, and firstWrong() finds it. Returns { el, input }.
export function numberField(value, label, set, { allowed = 'a number', ...props } = {}) {
  const wrong = h('div', { class: 'small bad-text', role: 'alert', hidden: true });
  const input = h('input', {
    type: 'number', step: 'any', value: String(value), 'aria-label': label, ...props,
    oninput: () => {
      const ok = set(input.value);
      input.setAttribute('aria-invalid', String(!ok));
      wrong.hidden = ok;
      if (!ok) wrong.textContent = `Not used yet: this has to be ${allowed}.`;
    },
  });
  return { input, el: h('span', { class: 'number-field' }, input, wrong) };
}

// The first field under `root` with a number that was refused, or null.
export const firstWrong = (root) => root.querySelector('input[aria-invalid="true"]');

/** Brings a field into view with the cursor in it, also when the card that it is in is closed. */
export function showField(el) {
  for (let d = el.closest('details'); d; d = d.parentElement?.closest('details')) d.open = true;
  el.scrollIntoView({ block: 'center' });
  focusOn(el);
}

// Lets the user choose a file on the phone. Resolves to it, or to null when none was chosen.
export function pickFile(accept) {
  return new Promise((resolve) => {
    const input = h('input', { type: 'file', accept, style: { display: 'none' } });
    const done = (f) => { input.remove(); resolve(f); };
    input.addEventListener('change', () => done(input.files[0] || null));
    input.addEventListener('cancel', () => done(null));
    document.body.append(input);
    input.click();
  });
}

/** What is in a file that the user chose: `as` 'arrayBuffer' or 'text'. The browser's own words when that fails (a file that is
 *  only in the cloud, on a phone without internet) do not say what to do. */
export async function readFile(file, as = 'arrayBuffer') {
  try {
    return await file[as]();
  } catch (e) {
    throw new Error('This file could not be read. Is it in the cloud? Save it on this phone or computer itself first, then choose it again.');
  }
}

// Gives the user `text` (JSON) as a download with this `name`.
export function saveFile(name, text, type = 'application/json') {
  const url = URL.createObjectURL(new Blob([text], { type }));
  const a = h('a', { href: url, download: name, style: { display: 'none' } });
  document.body.append(a);
  a.click();
  a.remove();
  setTimeout(() => URL.revokeObjectURL(url), 10000);
}

// Puts `text` on the clipboard. Without the browser's own way, which only works over https, it is copied
// from a field; and when that fails too, a dialog shows it. Resolves to whether it was copied.
export async function copyText(text) {
  try {
    await navigator.clipboard.writeText(text);
    return true;
  } catch (e) {
    // not over http
  }
  const area = h('textarea', { value: text, readOnly: true, 'aria-label': 'Text to copy', style: { position: 'fixed', left: '0', top: '0', opacity: '0' } });
  document.body.append(area);
  let ok = false;
  try {
    area.select();
    area.setSelectionRange(0, text.length);
    ok = document.execCommand('copy');
  } catch (e) {
    // shown below
  }
  area.remove();
  if (ok) return true;
  await modal('Copy this', null, (done) => {
    const shown = h('textarea', { value: text, readOnly: true, rows: 8, 'aria-label': 'Text to copy' });
    return {
      body: [h('p', { class: 'muted' }, 'This browser does not let the page copy it. Select the text and copy it yourself.'), shown,
        h('div', { class: 'row' }, h('button', { class: 'primary', onclick: () => done(null) }, 'Done'))],
      focus: () => shown.focus(),
    };
  });
  return false;
}

// The rows of a definition list (<dl class="kv">): `rows` are [name, value] pairs.
export function kvRows(rows) {
  return rows.map(([name, value]) => [h('dt', null, name), h('dd', null, value)]);
}

// The line of a list item that opens and closes what is under it (`isOpen`: open now).
export function rowButton(isOpen, onclick, ...children) {
  return h('button', {
    class: 'ghost grow', style: { textAlign: 'left', padding: '4px 0' }, 'aria-expanded': String(isOpen), onclick,
  }, children);
}

export function switchRow(label, checked, onchange, hint) {
  const input = h('input', { type: 'checkbox', role: 'switch', checked, onchange: () => onchange(input.checked) });
  return h('label', { class: 'switch' },
    h('span', { class: 'grow' }, label, hint ? h('div', { class: 'small muted' }, hint) : null),
    input);
}

// A control with its label above it and a hint below. On a touch screen only a tap on the control
// itself counts: a tap on the text beside it would open the keyboard too.
export function field(label, input, hint) {
  const onclick = (e) => {
    if (touchScreen() && !input.contains(e.target)) e.preventDefault();
  };
  return h('label', { class: 'field', onclick }, h('span', null, label), input,
    hint ? h('div', { class: 'small muted', style: { marginTop: '4px' } }, hint) : null);
}

// Password input with a show/hide button.
export function passwordInput(props) {
  const input = h('input', { type: 'password', autocomplete: 'new-password', autocapitalize: 'off', spellcheck: false, ...props });
  const btn = h('button', {
    type: 'button', class: 'ghost small',
    onclick: () => {
      input.type = input.type === 'password' ? 'text' : 'password';
      btn.textContent = input.type === 'password' ? 'Show' : 'Hide';
    },
  }, 'Show');
  return { el: h('div', { class: 'pw' }, input, btn), input };
}

// Choices side by side, `current` pressed. `wrap`: onto more lines on a narrow screen. `icons`:
// small, with the icon of each choice; then `label` says what is chosen.
export function segmented(options, current, onpick, { wrap = false, icons = false, label } = {}) {
  const group = h('div', { class: `segmented${wrap ? ' wrap' : ''}${icons ? ' icons' : ''}`, role: 'group', 'aria-label': label });
  for (const o of options) {
    group.append(h('button', {
      type: 'button', class: o.value === current ? 'on' : '', 'aria-pressed': String(o.value === current),
      'aria-label': icons ? o.label : null, title: icons ? o.label : null,
      onclick: () => onpick(o.value),
    }, icons ? icon(o.icon) : o.label));
  }
  return group;
}

export function fmtValue(v, decimals) {
  if (v === null || v === undefined || !Number.isFinite(v)) return '--';
  const d = Math.max(0, Math.min(6, decimals | 0));
  const s = v.toFixed(d);
  return /^-0(\.0+)?$/.test(s) ? s.slice(1) : s;
}

export function fmtBytes(n) {
  if (!Number.isFinite(n)) return '?';
  if (n < 1024) return `${n} B`;
  if (n < 1024 * 1024) return `${(n / 1024).toFixed(0)} KB`;
  return `${(n / 1024 / 1024).toFixed(2)} MB`;
}

export function fmtDuration(s) {
  s = Math.max(0, Math.floor(s));
  const d = Math.floor(s / 86400), hr = Math.floor((s % 86400) / 3600), m = Math.floor((s % 3600) / 60);
  if (d) return `${d} d ${hr} h`;
  if (hr) return `${hr} h ${m} min`;
  if (m) return `${m} min ${s % 60} s`;
  return `${s} s`;
}

export function debounce(fn, ms) {
  let t = null;
  return (...args) => {
    clearTimeout(t);
    t = setTimeout(() => fn(...args), ms);
  };
}

// Inline icons (24x24, stroke = currentColor).
const ICON_PATHS = {
  live: 'M3 12h4l3-8 4 16 3-8h4',
  display: 'M12 3a9 9 0 1 0 0 18 9 9 0 0 0 0-18zM12 12l5-4',
  logs: 'M4 4v16h16M8 15l4-5 3 3 5-7',
  network: 'M2 9a15 15 0 0 1 20 0M5 12.5a10 10 0 0 1 14 0M8.5 16a5 5 0 0 1 7 0M12 19.5h.01',
  can: 'M4 6h16M4 12h16M4 18h16M8 4v4M14 10v4M10 16v4',
  update: 'M12 3v12M7 10l5 5 5-5M4 21h16',
  profiles: 'M4 5h16v4H4zM4 11h16v4H4zM4 17h10v2H4z',
  alignLeft: 'M4 6h16M4 12h9M4 18h13',
  alignCenter: 'M4 6h16M7.5 12h9M5.5 18h13',
  alignRight: 'M4 6h16M11 12h9M7 18h13',
};

export function icon(name) {
  return svg('svg', { viewBox: '0 0 24 24', fill: 'none', stroke: 'currentColor', 'stroke-width': 2, 'stroke-linecap': 'round', 'stroke-linejoin': 'round', 'aria-hidden': 'true' },
    svg('path', { d: ICON_PATHS[name] || '' }));
}
