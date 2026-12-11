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
    if (v !== undefined && v !== null) el.setAttribute(k, v);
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
  const t = h('div', { class: `toast ${kind}`, role: 'status' }, message);
  host.append(t);
  setTimeout(() => t.remove(), ms);
}

// Dialogs name themselves by their title, so a screen reader reads it when one opens.
let dialogCount = 0;
function dialog(title, ...children) {
  const titleId = `dialog-title-${++dialogCount}`;
  return h('div', { class: 'dialog', role: 'dialog', 'aria-modal': 'true', 'aria-labelledby': titleId },
    h('h2', { id: titleId }, title), ...children);
}

// A modal question. Resolves to true (ok) or false.
export function ask({ title, body, ok = 'OK', cancel = 'Cancel', danger = false }) {
  return new Promise((resolve) => {
    const before = document.activeElement;
    const done = (v) => {
      overlay.remove();
      document.removeEventListener('keydown', onKey);
      if (before && before.isConnected) before.focus();  // back where the keyboard was
      resolve(v);
    };
    const onKey = (e) => { if (e.key === 'Escape') done(false); };
    const okBtn = h('button', { class: danger ? 'danger' : 'primary', onclick: () => done(true) }, ok);
    const overlay = h('div', { class: 'overlay', onclick: (e) => { if (e.target === overlay) done(false); } },
      dialog(title,
        typeof body === 'string' ? h('p', { class: 'muted' }, body) : body,
        h('div', { class: 'row' },
          cancel ? h('button', { onclick: () => done(false) }, cancel) : null,
          okBtn)));
    document.addEventListener('keydown', onKey);
    document.body.append(overlay);
    okBtn.focus();
  });
}

// A modal question with a text field. Resolves to the text, or null. `check(text)` returns
// a message that keeps the dialog open, or ''.
export function askText({ title, label, value = '', ok = 'OK', hint = '', check = () => '' }) {
  return new Promise((resolve) => {
    const input = h('input', { type: 'text', value, autocapitalize: 'off', spellcheck: false });
    const msg = h('p', { class: 'small', style: { color: 'var(--danger)' }, hidden: true });
    const before = document.activeElement;
    const done = (v) => {
      overlay.remove();
      document.removeEventListener('keydown', onKey);
      if (before && before.isConnected) before.focus();
      resolve(v);
    };
    const submit = () => {
      const why = check(input.value);
      if (why) {
        msg.textContent = why;
        msg.hidden = false;
        input.focus();
        return;
      }
      done(input.value.trim());
    };
    const onKey = (e) => {
      if (e.key === 'Escape') done(null);
      else if (e.key === 'Enter' && document.activeElement === input) submit();
    };
    const overlay = h('div', { class: 'overlay', onclick: (e) => { if (e.target === overlay) done(null); } },
      dialog(title,
        field(label, input, hint || null),
        msg,
        h('div', { class: 'row' },
          h('button', { onclick: () => done(null) }, 'Cancel'),
          h('button', { class: 'primary', onclick: submit }, ok))));
    document.addEventListener('keydown', onKey);
    document.body.append(overlay);
    input.focus();
    input.select();
  });
}

export function switchRow(label, checked, onchange, hint) {
  const input = h('input', { type: 'checkbox', role: 'switch', checked, onchange: () => onchange(input.checked) });
  return h('label', { class: 'switch' },
    h('span', { class: 'grow' }, label, hint ? h('div', { class: 'small muted' }, hint) : null),
    input);
}

export function field(label, input, hint) {
  return h('label', { class: 'field' }, h('span', null, label), input,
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

export function segmented(options, current, onpick) {
  const wrap = h('div', { class: 'segmented', role: 'group' });
  for (const o of options) {
    wrap.append(h('button', {
      type: 'button', class: o.value === current ? 'on' : '', 'aria-pressed': String(o.value === current),
      onclick: () => onpick(o.value),
    }, o.label));
  }
  return wrap;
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
  const wrapped = (...args) => {
    clearTimeout(t);
    t = setTimeout(() => fn(...args), ms);
  };
  wrapped.flush = (...args) => { clearTimeout(t); fn(...args); };
  return wrapped;
}

// Inline icons (24x24, stroke = currentColor).
const ICON_PATHS = {
  live: 'M3 12h4l3-8 4 16 3-8h4',
  display: 'M12 3a9 9 0 1 0 0 18 9 9 0 0 0 0-18zM12 12l5-4',
  network: 'M2 9a15 15 0 0 1 20 0M5 12.5a10 10 0 0 1 14 0M8.5 16a5 5 0 0 1 7 0M12 19.5h.01',
  can: 'M4 6h16M4 12h16M4 18h16M8 4v4M14 10v4M10 16v4',
  update: 'M12 3v12M7 10l5 5 5-5M4 21h16',
  profiles: 'M4 5h16v4H4zM4 11h16v4H4zM4 17h10v2H4z',
};

export function icon(name) {
  return svg('svg', { viewBox: '0 0 24 24', fill: 'none', stroke: 'currentColor', 'stroke-width': 2, 'stroke-linecap': 'round', 'stroke-linejoin': 'round', 'aria-hidden': 'true' },
    svg('path', { d: ICON_PATHS[name] || '' }));
}
