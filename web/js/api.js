// JSON API of the dashboard (see docs/web-api.md).

import { CODE_HEADER, PageSession, sessionKey, sessionProof } from './model/page_session.js';
import { sha256Hex } from './profile/sha256.js';

export class ApiError extends Error {
  constructor(message, status, lock = '') {
    super(message);
    this.status = status;
    // "login" or "closed": this device may not use the page (see onLocked). "session" or "repeat": the
    // dashboard did not carry the request out, and asking again did not help (see ask).
    this.lock = lock;
  }
}

// On another network than the dashboard's own, every request needs a code (model/page_session.js). For
// that this device keeps a secret after logging in, until a new password or "Log out every device", and
// this tab a session, until the dashboard restarts or needs its place. On the own Wi-Fi there is
// neither: requests go as they are.
const SECRET = 'dash.device';
let blockedSecret = '';  // storage blocked: logged in until the page is closed
let session = null;      // a PageSession
let starting = null;     // a promise, while one starts

try {
  localStorage.removeItem('dash.key');  // of the page up to 0.9.1
} catch (e) {
  // storage blocked
}

// Read every time: another tab may have logged in, or out.
function secretOfDevice() {
  try {
    return localStorage.getItem(SECRET) || blockedSecret;
  } catch (e) {
    return blockedSecret;
  }
}

export function setSecret(value) {
  session = null;
  blockedSecret = '';
  try {
    if (value) localStorage.setItem(SECRET, value);
    else localStorage.removeItem(SECRET);
  } catch (e) {
    blockedSecret = value;
  }
}

// `fn(lock)` is called when the dashboard refuses a request because this device has to log in
// ("login") or because the page is closed on its network ("closed").
let locked = () => {};
export function onLocked(fn) {
  locked = fn;
}

// The error for an answer that is none: `data` is the dashboard's JSON, which says why, or null.
function refused(data, status) {
  const lock = (data && data.lock) || '';
  if (lock === 'login' || lock === 'closed') locked(lock);
  return new ApiError((data && data.error) || `The dashboard answered ${status}.`, status, lock);
}

// What `ask` gives (a request, or the rest of its answer), with an error that says what to check
// when nothing comes.
async function reach(ask) {
  try {
    return await ask();
  } catch (e) {
    throw new ApiError('The dashboard is not reachable. Check the Wi-Fi connection.', 0);
  }
}

// The answer's JSON, or null when it has none.
async function jsonOf(res) {
  const text = await reach(() => res.text());
  try {
    return JSON.parse(text);
  } catch (e) {
    return null;
  }
}

// A request with its code, when this tab has a session. `line`: { method, uri, contentType, hash() }, see
// PageSession.code. `send(headers)` sends it with these headers added and gives { ok, value } or
// { status, data }, the dashboard's JSON that says why not. Resolves to `value`.
//
// Without a session, or with one that the dashboard does not know (any more), the dashboard refuses the
// request before it does anything with it, with a challenge to start one. So it can be sent once more.
async function ask(line, send) {
  for (let again = false; ; again = true) {
    const used = session;
    const answer = await send(used ? { [CODE_HEADER]: used.code({ ...line, hash: line.hash && line.hash() }) } : {});
    if (answer.ok) return answer.value;
    const { status } = answer;
    const data = answer.data || {};
    if (data.lock === 'repeat') {
      // The browser sent it twice by itself, as the first answer got lost. That answer comes with this
      // one, unless it is too long ago.
      if (data.first && data.first.status < 300) return data.first.answer;
      if (data.first) throw refused(data.first.answer, data.first.status);
      if (line.method === 'GET' && !again) continue;
    } else if ((data.lock === 'session' || data.lock === 'login') && data.challenge && !again) {
      await newSession(used, data.challenge);
      continue;
    }
    throw refused(answer.data, status);
  }
}

// A session for this tab in the place of `old`, one for all the requests that were refused.
function newSession(old, challenge) {
  if (session !== old) return null;  // there is one already
  if (!starting) starting = startSession(challenge).finally(() => { starting = null; });
  return starting;
}

async function startSession(challenge) {
  for (let tries = 1; ; tries++) {
    const secret = secretOfDevice();
    if (!secret) throw refused({ lock: 'login', error: 'Log in first.' }, 401);
    const { ok, value, status, data } = await sendFetch('/api/session', requestInit('POST', {
      challenge, proof: sessionProof(secret, challenge),
    }), 8000, jsonOf);
    if (ok) {
      // Without one the device is on the dashboard's own Wi-Fi by now.
      session = value && value.session ? new PageSession(value.session, sessionKey(secret, challenge, value.session)) : null;
      return;
    }
    const lock = data && data.lock;
    // Too late (the phone slept in between), or another tab has just logged in: with this challenge.
    const other = lock === 'login' && secretOfDevice() !== secret;
    if ((lock === 'session' || other) && data.challenge && tries < 3) {
      challenge = data.challenge;
      continue;
    }
    if (lock === 'login' && !other) setSecret('');  // logged out, or a new password
    throw refused(data, status);
  }
}

// fetch() and reading its answer with `read(res)`, both within `timeout`: a connection can also
// stall halfway the answer. `init.signal` stops it sooner. As `send` of ask().
async function sendFetch(path, init, timeout, read) {
  const ctrl = new AbortController();
  const stop = () => ctrl.abort();
  const timer = setTimeout(stop, timeout);
  const { signal } = init;
  if (signal) {
    if (signal.aborted) stop();
    else signal.addEventListener('abort', stop, { once: true });
  }
  try {
    const res = await reach(() => fetch(path, { ...init, signal: ctrl.signal }));
    if (!res.ok) return { status: res.status, data: await jsonOf(res) };
    return { ok: true, value: await read(res) };
  } finally {
    clearTimeout(timer);
    if (signal) signal.removeEventListener('abort', stop);
  }
}

function request(path, init, timeout, read) {
  const uri = onTheWire(path);
  const { method, body, headers } = init;
  const line = {
    method, uri, contentType: headers['Content-Type'],
    hash: () => (body === undefined ? undefined : sha256Hex(new TextEncoder().encode(body))),
  };
  const answer = ask(line, (code) => sendFetch(uri, { ...init, headers: { ...headers, ...code } }, timeout, read));
  underWay += 1;
  const done = () => {
    underWay -= 1;
    setTimeout(lookWhetherQuiet, 0);  // whoever asked draws it first, and may have more to ask
  };
  answer.then(done, done);
  return answer;
}

let underWay = 0;
let quiet = [];
function lookWhetherQuiet() {
  if (underWay > 0) return;
  for (const resolve of quiet.splice(0)) resolve();
}

// Resolves when no request waits for its answer any more, or else after `most` ms: a tab is only shown when what it
// starts with is there, as its parts would move under a finger while they fill.
export function answersAreIn(most) {
  return new Promise((resolve) => {
    quiet.push(resolve);
    setTimeout(lookWhetherQuiet, 0);
    setTimeout(resolve, most);
  });
}

// The path with its query as the browser sends it, which is what the code covers.
function onTheWire(path) {
  const { pathname, search } = new URL(path, 'http://dashboard');
  return pathname + search;
}

// The fetch options of an API call. Every request that changes something says
// application/json, also without a body: the dashboard refuses changes of any other type,
// the kind another website could send through this browser (docs/web-api.md, Security).
export function requestInit(method, body) {
  const init = { method, cache: 'no-store', headers: {} };
  if (method !== 'GET' && method !== 'HEAD') init.headers['Content-Type'] = 'application/json';
  if (body !== undefined) init.body = typeof body === 'string' ? body : JSON.stringify(body);
  return init;
}

// Calls the API. Throws ApiError with the dashboard's own message when it answers with an
// error, or a "not reachable" message when it does not answer at all.
export function api(method, path, body, { timeout = 8000 } = {}) {
  return request(path, requestInit(method, body), timeout, jsonOf);
}

// Uploads a file as the raw request body, with progress (0..1). Resolves to the JSON answer.
// Once all of it is sent, the dashboard has `answerMs` to answer. Seen on 2026-12-20, with the
// power cut while a picture was saved: Chrome found the connection dead after about 45 s and sent
// the PUT again by itself, and the dashboard saved that one 60 s after the first was sent (a POST
// is not sent again). A browser that does not do so waits until this gives up; without it the
// page waited the whole ten minutes. On another network than the own Wi-Fi the dashboard refuses such
// a second one, as its code was used or its session is gone, and ask() makes the best of that.
// `same`: what is still true when it broke off.
export async function upload(path, file, onProgress, { method = 'POST', answerMs = 3 * 60 * 1000, same = 'Nothing was changed' } = {}) {
  const uri = onTheWire(path);
  const line = { method, uri, contentType: 'application/octet-stream' };
  if (session || secretOfDevice()) {
    // Something small first: when the session is gone, it is a pity to find that out with the whole file.
    await api('GET', '/api/device');
    // Exactly what the code is made of, also when the file changes meanwhile.
    file = new Uint8Array(await new Blob([file]).arrayBuffer());
    let hash = '';
    line.hash = () => (hash = hash || sha256Hex(file));
  }
  return ask(line, (code) => sendUpload(line, code, file, onProgress, answerMs, same));
}

// As `send` of ask().
function sendUpload({ method, uri, contentType }, code, file, onProgress, answerMs, same) {
  return new Promise((resolve, reject) => {
    const xhr = new XMLHttpRequest();
    let waiting = null;  // for the answer, once all is sent
    const unanswered = () => Object.assign(new ApiError('The dashboard got the file but did not answer; it may have restarted. Look whether the change is there, and try again if it is not.', 0), { unanswered: true });
    const end = (fn) => (...args) => { clearTimeout(waiting); fn(...args); };
    xhr.open(method, uri);
    xhr.setRequestHeader('Content-Type', contentType);
    for (const [name, value] of Object.entries(code)) xhr.setRequestHeader(name, value);
    xhr.upload.onprogress = (e) => { if (e.lengthComputable && onProgress) onProgress(e.loaded / e.total); };
    xhr.upload.onload = () => {
      waiting = setTimeout(() => {
        xhr.abort();
        reject(unanswered());
      }, answerMs);
    };
    xhr.onload = end(() => {
      let data = null;
      try { data = JSON.parse(xhr.responseText); } catch (e) { data = null; }
      if (xhr.status >= 200 && xhr.status < 300) resolve({ ok: true, value: data });
      else resolve({ status: xhr.status, data });
    });
    xhr.onerror = end(() => reject(waiting ? unanswered() : new ApiError(`The connection broke off during the upload. ${same}; try again.`, 0)));
    xhr.ontimeout = end(() => reject(new ApiError(`The upload took too long. ${same}; try again.`, 0)));
    xhr.timeout = 10 * 60 * 1000;
    xhr.send(file);
  });
}

// Fetches a file as bytes (or text). Throws ApiError like api().
export function download(path, { as = 'bytes', timeout = 20000, signal = null } = {}) {
  return request(path, { ...requestInit('GET'), signal }, timeout, (res) => reach(async () => (
    as === 'text' ? res.text() : new Uint8Array(await res.arrayBuffer()))));
}

// Calls `fn` (async) every `ms`, counted from the end of the previous call, until the
// returned function is called (also from inside `fn`). Unlike setInterval, requests never
// pile up on a slow link: each one waiting there holds a connection to the dashboard, and
// it has only a few. Errors are `fn`'s own business; a throw does not stop the polling.
export function repeat(fn, ms, { now = false } = {}) {
  let stopped = false;
  let timer = null;
  const run = async () => {
    timer = null;
    try {
      await fn();
    } catch (e) {
      // fn reports its own errors
    }
    if (!stopped) timer = setTimeout(run, ms);
  };
  if (now) run();
  else timer = setTimeout(run, ms);
  return () => {
    stopped = true;
    clearTimeout(timer);
  };
}

// The screen settings, for whoever changes something in them outside the Display tab. While the dashboard cannot read those of the
// user it shows the standard ones: saving these with a change would write over all pages and alerts.
export async function screenToChange() {
  const { device } = await api('GET', '/api/info');
  if (device.screenUnread) throw new Error('the dashboard cannot read your pages and alerts now, and this would replace them. Restart it first (Update tab, Device).');
  return api('GET', '/api/screen');
}
