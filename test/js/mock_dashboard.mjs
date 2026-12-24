// The dashboard behind the page in a test: tools/mock_server.mjs in a process of its own, and
// fetch and XMLHttpRequest that go there (or nowhere, or get the answer a test gives them).

import { spawn } from 'node:child_process';
import { fileURLToPath } from 'node:url';

import { installBrowser, until, wait } from './fake_browser.mjs';

const SERVER = fileURLToPath(new URL('../../tools/mock_server.mjs', import.meta.url));
const realFetch = globalThis.fetch;

// Starts the mock server (with `options`, as on its command line; none: no server, only the
// answers a test gives) and points the page's requests at it. Returns the dashboard:
//  - requests: what the page asked, in order: { method, path, body }, and the request's `signal` and
//    `headers`
//  - answers: "PUT /api/wifi" (the query does not count) -> { status, json }, { bytes }, or a
//    function of the request giving one; these go before the server's own answer
//  - offline: true: nothing answers
export async function startDashboard({ server = true, options = [] } = {}) {
  let child = null;
  let base = '';
  if (server) {
    child = spawn(process.execPath, [SERVER, '0', ...options], { stdio: ['ignore', 'pipe', 'inherit'] });
    base = await new Promise((resolve, reject) => {
      let out = '';
      child.stdout.on('data', (chunk) => {
        out += chunk;
        const url = /http:\/\/localhost:\d+/.exec(out);
        if (url) resolve(url[0]);
      });
      child.once('exit', (code) => reject(new Error(`The mock server stopped (${code}): ${out}`)));
    });
  }

  const dash = {
    requests: [], answers: {}, offline: false,
    base, real: realFetch,  // the mock server itself, past the page
    waiting: 0,  // requests without an answer yet
    // The requests for `what` ("PUT /api/screen"), with their JSON bodies read.
    asked: (what) => dash.requests.filter((r) => `${r.method} ${r.path.split('?')[0]}` === what),
    // Until nothing the page asked is under way any more.
    async quiet() {
      for (let quiet = 0; quiet < 3; quiet = dash.waiting ? 0 : quiet + 1) await wait(2);
    },
    stop() {
      if (child) child.kill();
      globalThis.fetch = realFetch;
      delete globalThis.XMLHttpRequest;
    },
  };

  async function ask(...request) {
    dash.waiting++;
    try {
      return await answer(...request);
    } finally {
      dash.waiting--;
    }
  }
  async function answer(method, path, body, init = {}) {
    let seen = body;
    if (typeof body === 'string') {
      try { seen = JSON.parse(body); } catch { /* not JSON */ }
    }
    const request = { method, path, body: seen };
    // Not compared by deepEqual.
    Object.defineProperties(request, { signal: { value: init.signal }, headers: { value: init.headers || {} } });
    dash.requests.push(request);
    if (dash.offline) throw new TypeError('fetch failed');
    let given = dash.answers[`${method} ${path.split('?')[0]}`];
    if (typeof given === 'function') given = await given(request);
    if (given) return new Response(given.bytes ?? JSON.stringify(given.json ?? { ok: true }), { status: given.status ?? 200 });
    if (!base) return new Response('{"ok":false,"error":"Not found."}', { status: 404 });
    return realFetch(base + path, { ...init, method, body });
  }

  globalThis.fetch = (path, init = {}) => ask(init.method || 'GET', path, init.body, init);
  globalThis.XMLHttpRequest = class {
    upload = {};
    headers = {};
    open(method, path) { Object.assign(this, { method, path }); }
    setRequestHeader(name, value) { this.headers[name] = value; }
    async send(body) {
      const bytes = new Uint8Array(await new Blob([body]).arrayBuffer());
      const half = bytes.length >> 1;
      this.upload.onprogress({ lengthComputable: true, loaded: half, total: bytes.length });
      try {
        const res = await ask(this.method, this.path, bytes, { headers: this.headers });
        this.status = res.status;
        this.responseText = await res.text();
      } catch {
        this.onerror();
        return;
      }
      this.upload.onprogress({ lengthComputable: true, loaded: bytes.length, total: bytes.length });
      this.onload();
    }
  };
  return dash;
}

// A browser with one page (a module of web/js/pages/) open against `dash`, its waits ten times as
// short. close() leaves the page and forgets the answers the test gave; wait for it.
export function pageBench(dash) {
  const browser = installBrowser({ page: true, speed: 10 });
  const listeners = new Set();
  const states = new Set();
  const held = new Set();
  let leave = null;
  dash.requests.length = 0;
  const bench = {
    view: document.getElementById('view'),
    toasts: [],     // [text, kind] of every message
    navigated: [],  // the tabs the page sent the user to
    // The live connection as the page gets it; say() is the dashboard.
    live: {
      listeners,
      on(fn) { listeners.add(fn); return () => listeners.delete(fn); },
      onState(fn) { states.add(fn); fn('open'); return () => states.delete(fn); },
      state(now) { for (const fn of states) fn(now); },
      say(extra) {
        const msg = { t: 'live', gen: 1, pg: 1, page: 0, pages: 2, can: {}, v: [], ...extra };
        for (const fn of listeners) fn(msg);
      },
    },
    async open(page, ctx = {}) {
      leave = await page.mount(bench.view, {
        live: bench.live, toast: (text, kind) => bench.toasts.push([text, kind]), navigate: (id) => bench.navigated.push(id),
        catalog: { get: async () => (await fetch('/api/catalog')).json() }, ...ctx,
      });
    },
    // The answer to `what` ("GET /api/logs/3") waits until the function that this returns is called, or the test ends.
    hold(what) {
      let go;
      const gate = new Promise((r) => { go = r; });
      held.add(go);
      dash.answers[what] = () => gate.then(() => undefined);
      return go;
    },
    toasted: (text) => until(() => bench.toasts.find(([t]) => t.startsWith(text)), `the message "${text}"`),
    dialog: () => until(() => document.body.querySelector('.overlay'), 'a question'),
    leave() {
      if (leave) leave();
      leave = null;
    },
    // Not in the middle of something: what the page still waits for comes first.
    async close() {
      for (const go of held) go();
      bench.leave();
      browser.stopTimers();
      await dash.quiet();
      browser.uninstall();
      dash.answers = {};
      dash.offline = false;
    },
  };
  return bench;
}
