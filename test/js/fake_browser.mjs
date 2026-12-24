// Just enough of a browser to run the web page's modules in node: the DOM the page uses
// (web/js/ui.js and pages/), events, storage, the address bar and a WebSocket the test plays.
// It does no layout: every element has the same rectangle unless a test gives it one (`rect`).
// Not a browser: what it does not know it leaves out, so check looks in a real one.

import { readFileSync } from 'node:fs';

// ---- events ----------------------------------------------------------------------------------

class Target {
  #listeners = [];

  addEventListener(type, fn, options) {
    const capture = options === true || !!(options && options.capture);
    if (!this.#listeners.some((l) => l.type === type && l.fn === fn && l.capture === capture)) {
      this.#listeners.push({ type, fn, capture });
    }
  }

  removeEventListener(type, fn, options) {
    const capture = options === true || !!(options && options.capture);
    this.#listeners = this.#listeners.filter((l) => !(l.type === type && l.fn === fn && l.capture === capture));
  }

  listenerCount(type) {
    return this.#listeners.filter((l) => l.type === type).length;
  }

  handle(event, capture) {
    event.currentTarget = this;
    for (const l of [...this.#listeners]) {
      if (l.type === event.type && l.capture === capture) l.fn.call(this, event);
    }
  }

  // The way up: an element's parents, the document and the window.
  path() {
    return [this];
  }

  // Sends an event of `type` with the fields of `init`. Returns the event.
  fire(type, init = {}) {
    const event = {
      type, target: this, defaultPrevented: false, stopped: false, button: 0, pointerId: 1, clientX: 0, clientY: 0,
      preventDefault() { this.defaultPrevented = true; },
      stopPropagation() { this.stopped = true; },
      ...init,
    };
    const path = this.path();
    for (const t of [...path].reverse()) if (!event.stopped) t.handle(event, true);
    for (const t of init.bubbles === false ? [this] : path) if (!event.stopped) t.handle(event, false);
    return event;
  }
}

// ---- nodes -----------------------------------------------------------------------------------

export class FakeNode extends Target {
  constructor(document) {
    super();
    // Hidden from assert, that otherwise prints the whole page when a check of a node fails.
    const own = (name, value) => Object.defineProperty(this, name, { value, writable: true });
    own('ownerDocument', document);
    own('parentNode', null);
    own('childNodes', []);
  }

  path() {
    const out = [];
    for (let n = this; n; n = n.parentNode) out.push(n);
    if (out.at(-1) === this.ownerDocument.documentElement) out.push(this.ownerDocument, this.ownerDocument.defaultView);
    return out;
  }

  get isConnected() {
    return this.ownerDocument.documentElement.contains(this);
  }

  get firstChild() { return this.childNodes[0] || null; }
  get lastChild() { return this.childNodes.at(-1) || null; }
  get textContent() { return this.childNodes.map((c) => c.textContent).join(''); }

  set textContent(text) {
    for (const c of [...this.childNodes]) c.remove();
    if (text !== '') this.append(String(text));
  }

  contains(other) {
    for (let n = other; n; n = n.parentNode) if (n === this) return true;
    return false;
  }

  insert(nodes, at) {
    const list = nodes.map((n) => (n instanceof FakeNode ? n : new FakeText(this.ownerDocument, String(n))));
    for (const n of list) {
      if (n.contains(this)) throw new Error('A node cannot be put inside itself.');
      n.remove();
    }
    this.childNodes.splice(Math.min(at, this.childNodes.length), 0, ...list);
    for (const n of list) n.parentNode = this;
  }

  append(...nodes) { this.insert(nodes, this.childNodes.length); }
  prepend(...nodes) { this.insert(nodes, 0); }

  removeChild(child) {
    if (child.parentNode !== this) throw new Error('Not a child of this node.');
    child.remove();
    return child;
  }

  remove() {
    if (!this.parentNode) return;
    this.parentNode.childNodes = this.parentNode.childNodes.filter((c) => c !== this);
    this.parentNode = null;
  }

  replaceWith(...nodes) {
    const parent = this.parentNode;
    const at = parent.childNodes.indexOf(this);
    this.remove();
    parent.insert(nodes, at);
  }
}

class FakeText extends FakeNode {
  #text;
  constructor(document, text) {
    super(document);
    this.#text = text;
  }
  get textContent() { return this.#text; }
  set textContent(text) { this.#text = String(text); }
}

// The properties a tag has besides those of every element, with their start value. h() in
// web/js/ui.js sets a property when the element has it, and an attribute otherwise.
const PROPS = {
  input: {
    type: 'text', value: '', checked: false, disabled: false, placeholder: '', maxLength: -1, min: '', max: '', step: '',
    inputMode: '', autocomplete: '', accept: '',
  },
  button: { type: 'submit', disabled: false, value: '' },
  select: { disabled: false },
  option: { disabled: false, label: '' },
  optgroup: { label: '' },
  a: { href: '', target: '', rel: '', download: '' },
};

const kebab = (name) => name.replace(/[A-Z]/g, (c) => `-${c.toLowerCase()}`);

// An element's style: its properties as plain fields, and custom properties (--name) through
// setProperty, as a browser has them. The methods are not enumerable: a test compares the fields.
function fakeStyle() {
  const style = {};
  Object.defineProperties(style, {
    setProperty: { value(name, value) { style[name] = String(value); } },
    getPropertyValue: { value(name) { return style[name] ?? ''; } },
    removeProperty: { value(name) { delete style[name]; } },
  });
  return style;
}

export class FakeElement extends FakeNode {
  #attributes = new Map();

  constructor(document, tag, namespace = null) {
    super(document);
    this.tagName = namespace ? tag : tag.toUpperCase();
    this.localName = tag;
    this.namespaceURI = namespace;
    this.style = fakeStyle();
    this.id = '';
    this.title = '';
    this.role = null;
    this.hidden = false;
    this.spellcheck = true;
    this.autocapitalize = '';
    this.rect = null;  // what getBoundingClientRect() answers, if a test needs it
    this.captured = new Set();
    this.scrolledTo = 0;
    const element = this;
    this.dataset = new Proxy({}, {
      get: (_, k) => element.getAttribute(`data-${kebab(String(k))}`) ?? undefined,
      set: (_, k, v) => { element.setAttribute(`data-${kebab(String(k))}`, v); return true; },
      has: (_, k) => element.#attributes.has(`data-${kebab(String(k))}`),
    });
    this.className = '';
    this.classList = {
      list: () => element.className.split(/\s+/).filter(Boolean),
      contains(name) { return this.list().includes(name); },
      add(...names) { element.className = [...new Set([...this.list(), ...names])].join(' '); },
      remove(...names) { element.className = this.list().filter((c) => !names.includes(c)).join(' '); },
      toggle(name, on = !this.contains(name)) {
        if (on) this.add(name);
        else this.remove(name);
        return on;
      },
    };
    Object.assign(this, PROPS[tag]);
  }

  get children() { return this.childNodes.filter((c) => c instanceof FakeElement); }
  get childElementCount() { return this.children.length; }
  get offsetParent() {
    for (let n = this; n; n = n.parentNode) {
      if (n.hidden || (n.parentNode?.localName === 'details' && !n.parentNode.open && n.localName !== 'summary')) return null;
    }
    return this.parentNode;
  }

  setAttribute(name, value) {
    if (name === 'class') this.className = String(value);
    else if (name === 'id') this.id = String(value);
    else this.#attributes.set(name, String(value));
  }

  getAttribute(name) {
    if (name === 'class') return this.className || null;
    if (name === 'id') return this.id || null;
    if (this.#attributes.has(name)) return this.#attributes.get(name);
    return ['role', 'href', 'title', 'type', 'label'].includes(name) && this[name] ? String(this[name]) : null;
  }

  matches(selector) {
    return selector.split(',').some((s) => matches(this, s.trim()));
  }

  closest(selector) {
    for (let n = this; n instanceof FakeElement; n = n.parentNode) if (n.matches(selector)) return n;
    return null;
  }

  querySelectorAll(selector) {
    const out = [];
    for (const c of this.children) {
      if (c.matches(selector)) out.push(c);
      out.push(...c.querySelectorAll(selector));
    }
    return out;
  }

  querySelector(selector) { return this.querySelectorAll(selector)[0] || null; }

  getBoundingClientRect() {
    const r = this.rect || { left: 0, top: 0, width: 466, height: 466 };
    return { ...r, right: r.left + r.width, bottom: r.top + r.height };
  }

  focus() { this.#moveFocus(this); }
  blur() { if (this.ownerDocument.activeElement === this) this.#moveFocus(null); }
  #moveFocus(to) {
    const doc = this.ownerDocument;
    const from = doc.activeElement === doc.body ? null : doc.activeElement;
    if (from === to) return;
    doc.activeElement = to || doc.body;
    if (from) from.fire('focusout', { relatedTarget: to });
    if (to) to.fire('focusin', { relatedTarget: from });
  }
  select() {}
  scrollIntoView() { this.scrolledTo++; }
  setPointerCapture(id) { this.captured.add(id); }
  hasPointerCapture(id) { return this.captured.has(id); }
  releasePointerCapture(id) { this.captured.delete(id); }

  // A tap: nothing on a button that is off; a checkbox changes first.
  click() {
    if (this.disabled) return;
    const box = this.localName === 'input' && this.type === 'checkbox';
    if (box) this.checked = !this.checked;
    this.fire('click');
    if (box) {
      this.fire('input');
      this.fire('change');
    }
  }
}

class FakeOption extends FakeElement {
  #value = null;
  selected = false;
  get value() { return this.#value ?? this.textContent; }
  set value(v) { this.#value = String(v); }
}

class FakeSelect extends FakeElement {
  #nothing = false;  // a value was set that no option has

  get options() { return this.querySelectorAll('option'); }

  get value() {
    const options = this.options;
    const chosen = options.filter((o) => o.selected).at(-1) || (this.#nothing ? null : options[0]);
    return chosen ? chosen.value : '';
  }

  set value(v) {
    const options = this.options;
    const chosen = options.find((o) => o.value === String(v));
    for (const o of options) o.selected = o === chosen;
    this.#nothing = !chosen;
  }

  insert(nodes, at) {
    super.insert(nodes, at);
    this.#nothing = false;
  }
}

class FakeDetails extends FakeElement {
  #open = false;
  get open() { return this.#open; }
  set open(on) {
    if (this.#open === !!on) return;
    this.#open = !!on;
    queueMicrotask(() => this.fire('toggle', { bubbles: false }));
  }
}

// A canvas that remembers what was asked of it: context.calls holds [name, ...arguments].
class FakeCanvas extends FakeElement {
  width = 300;
  height = 150;
  #context = null;

  getContext() {
    if (!this.#context) {
      const pixels = (w, h) => ({ width: w, height: h, data: new Uint8ClampedArray(w * h * 4) });
      const calls = [];
      const own = {
        calls,
        createImageData: pixels,
        getImageData: (x, y, w, h) => pixels(w, h),
      };
      this.#context = new Proxy(own, {
        get: (t, k) => (k in t ? t[k] : (...args) => { calls.push([k, ...args]); }),
      });
    }
    return this.#context;
  }

  toDataURL() { return `data:image/png,${this.width}x${this.height}`; }
}

const CLASSES = { option: FakeOption, select: FakeSelect, details: FakeDetails, canvas: FakeCanvas };

// One selector without a comma: tag, .class, #id, [attribute] and [attribute="value"] together,
// and a space for "somewhere inside".
function matches(el, selector) {
  const parts = selector.match(/(?:\[[^\]]*\]|[^\s[])+/g);
  const own = parts.pop();
  for (const [, tag, cls, id, attr, value] of own.matchAll(/([\w-]+)|\.([\w-]+)|#([\w-]+)|\[([\w-]+)(?:="([^"]*)")?\]/g)) {
    if (tag && el.localName !== tag) return false;
    if (cls && !el.classList.contains(cls)) return false;
    if (id && el.id !== id) return false;
    if (attr && (el.getAttribute(attr) === null || (value !== undefined && el.getAttribute(attr) !== value))) return false;
  }
  if (!parts.length) return true;
  return el.parentNode instanceof FakeElement && !!el.parentNode.closest(parts.join(' '));
}

class FakeDocument extends Target {
  constructor() {
    super();
    this.defaultView = null;
    this.title = '';
    this.visibilityState = 'visible';
    this.documentElement = null;
    this.documentElement = this.createElement('html');
    this.body = this.createElement('body');
    this.documentElement.append(this.body);
    this.activeElement = this.body;
  }

  get hidden() { return this.visibilityState !== 'visible'; }
  path() { return [this, this.defaultView]; }
  createElement(tag) { return new (CLASSES[tag] || FakeElement)(this, tag); }
  createElementNS(ns, tag) { return new FakeElement(this, tag, ns); }
  getElementById(id) { return this.documentElement.querySelector(`#${id}`); }
  querySelector(selector) { return this.documentElement.querySelector(selector); }
  querySelectorAll(selector) { return this.documentElement.querySelectorAll(selector); }

  // Fills the body with the body of an HTML file (elements, attributes and text; no scripts).
  load(html) {
    const VOID = new Set(['meta', 'link', 'br', 'input']);
    let at = this.body;
    for (const [, close, tag, attrs, text] of html.match(/<body>([\s\S]*)<\/body>/)[1].matchAll(/<(\/?)(\w+)([^>]*)>|([^<]+)/g)) {
      if (text !== undefined) {
        if (text.trim()) at.append(text);
      } else if (close) {
        at = at.parentNode;
      } else {
        const el = this.createElement(tag);
        for (const [, name, value] of attrs.matchAll(/([\w-]+)(?:="([^"]*)")?/g)) {
          if (name === 'hidden') el.hidden = true;
          else el.setAttribute(name, value ?? '');
        }
        at.append(el);
        if (!VOID.has(tag)) at = el;
      }
    }
  }
}

// ---- the rest of the browser -------------------------------------------------------------------

class FakeStorage {
  #items = new Map();
  blocked = false;  // as a browser that refuses storage: every call throws

  #check() {
    if (this.blocked) throw new Error('The storage is blocked.');
  }
  getItem(key) { this.#check(); return this.#items.get(key) ?? null; }
  setItem(key, value) { this.#check(); this.#items.set(key, String(value)); }
  removeItem(key) { this.#check(); this.#items.delete(key); }
  get size() { return this.#items.size; }
}

// The other end is the test: `FakeWebSocket.all` holds every one made; open(), message() and
// drop() are what the dashboard does.
export class FakeWebSocket {
  static CONNECTING = 0;
  static OPEN = 1;
  static CLOSED = 3;
  static all = [];
  static refuse = false;  // the next ones cannot even be made

  constructor(url) {
    if (FakeWebSocket.refuse) throw new Error('No WebSocket.');
    this.url = url;
    this.readyState = FakeWebSocket.CONNECTING;
    this.sent = [];
    FakeWebSocket.all.push(this);
  }
  static get last() { return FakeWebSocket.all.at(-1); }

  open() {
    this.readyState = FakeWebSocket.OPEN;
    this.onopen();
  }
  message(data) { this.onmessage({ data: typeof data === 'string' ? data : JSON.stringify(data) }); }
  drop() {
    this.readyState = FakeWebSocket.CLOSED;
    this.onclose();
  }
  send(text) { this.sent.push(JSON.parse(text)); }
  close() { if (this.readyState !== FakeWebSocket.CLOSED) this.drop(); }
}

const realTimers = { setTimeout: globalThis.setTimeout, setInterval: globalThis.setInterval };

// The page's timers, `speed` times as fast (a wait for a restart takes a moment), that stop
// when the browser goes, so a page that polls does not keep the test going.
function pageTimers(speed) {
  const running = new Set();
  const start = (make) => (fn, ms = 0, ...args) => {
    const timer = make(fn, ms / speed, ...args);
    running.add(timer);
    return timer;
  };
  return {
    globals: { setTimeout: start(realTimers.setTimeout), setInterval: start(realTimers.setInterval) },
    stop() { for (const t of running) clearTimeout(t); },
  };
}

// Puts a browser in the globals, with the body of web/index.html when `page`. `speed`: see
// pageTimers(); without it the timers are left alone (for mock.timers). Returns
// { window, document, location, stopTimers(), uninstall() }.
export function installBrowser({ page = false, speed = 0 } = {}) {
  const document = new FakeDocument();
  if (page) document.load(readFileSync(new URL('../../web/index.html', import.meta.url), 'utf8'));

  const window = new Target();
  document.defaultView = window;
  window.scrolled = [];
  window.scrollBy = (x, y) => window.scrolled.push([x, y]);
  window.scrollTo = () => {};

  const visited = [''];
  const moved = () => queueMicrotask(() => window.fire('hashchange'));
  const location = {
    protocol: 'http:', host: 'dash.test', reloads: 0,
    get hash() { return visited.at(-1); },
    set hash(h) {
      if (h === visited.at(-1)) return;
      visited.push(h);
      moved();
    },
    reload() { this.reloads++; },
  };
  const history = {
    back() {
      if (visited.length < 2) return;
      visited.pop();
      moved();
    },
  };

  FakeWebSocket.all = [];
  FakeWebSocket.refuse = false;
  const timers = speed ? pageTimers(speed) : null;
  const globals = {
    ...(timers && timers.globals),
    window, document, location, history, Node: FakeNode, WebSocket: FakeWebSocket,
    sessionStorage: new FakeStorage(), localStorage: new FakeStorage(),
    requestAnimationFrame: (fn) => globalThis.setTimeout(() => fn(performance.now()), 0),
    createImageBitmap: async (file) => {
      if (!file.picture) throw new Error('Not a picture.');
      return { ...file.picture, close() {} };
    },
  };
  const before = new Map();
  for (const [name, value] of Object.entries(globals)) {
    before.set(name, Object.getOwnPropertyDescriptor(globalThis, name));
    Object.defineProperty(globalThis, name, { value, configurable: true, writable: true, enumerable: false });
  }
  return {
    window, document, location,
    stopTimers() { if (timers) timers.stop(); },
    uninstall() {
      this.stopTimers();
      for (const [name, was] of before) {
        if (was) Object.defineProperty(globalThis, name, was);
        else delete globalThis[name];
      }
    },
  };
}

// ---- finding and using things as a person does ---------------------------------------------------

// The first element of `tag` under `root` whose text is (or matches) `text`.
export function byText(root, tag, text) {
  const found = root.querySelectorAll(tag).find((el) => (text instanceof RegExp ? text.test(el.textContent) : el.textContent === text));
  if (!found) throw new Error(`No <${tag}> with ${text} in: ${root.textContent.slice(0, 400)}`);
  return found;
}

export const hasText = (root, tag, text) => root.querySelectorAll(tag)
  .some((el) => (text instanceof RegExp ? text.test(el.textContent) : el.textContent === text));

// The control with this aria-label, or in the label (ui.js field, switchRow) that starts with it.
export function control(root, label) {
  const named = root.querySelectorAll('[aria-label]').find((el) => el.getAttribute('aria-label') === label);
  if (named) return named;
  const row = root.querySelectorAll('label').find((l) => l.textContent.startsWith(label) && l.querySelector('input, select'));
  if (!row) throw new Error(`No control "${label}" in: ${root.textContent.slice(0, 400)}`);
  return row.querySelector('input, select');
}

export function press(root, text, tag = 'button') {
  const el = byText(root, tag, text);
  if (el.disabled) throw new Error(`"${text}" is off.`);
  el.click();
  return el;
}

// Types into a field and leaves it, or picks an option of a select.
export function enter(el, value) {
  el.value = String(value);
  el.fire('input');
  el.fire('change');
}

// Real time, whatever the speed of the page's timers.
export const wait = (ms) => new Promise((r) => { realTimers.setTimeout(r, ms); });

// Waits (in real time) until `fn` gives something truthy, and returns that.
export async function until(fn, what = 'the page to change', ms = 8000) {
  const end = performance.now() + ms;
  for (;;) {
    const v = await fn();
    if (v) return v;
    if (performance.now() > end) throw new Error(`Waited ${ms} ms for ${what}.`);
    await wait(5);
  }
}
