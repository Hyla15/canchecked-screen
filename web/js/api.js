// JSON API of the dashboard (see docs/web-api.md).

export class ApiError extends Error {
  constructor(message, status, lock = '') {
    super(message);
    this.status = status;
    this.lock = lock;  // "login" or "closed": this device may not use the page (see onLocked)
  }
}

// On another network than the dashboard's own, every request needs the key that logging in
// gives. It goes in a header, which a browser never sends by itself: a cookie would go along
// with a request that another website starts. Kept on this device until a new password.
const KEY = 'dash.key';
let key = null;  // null: not read from the storage yet

function keyHeader() {
  if (key === null) {
    try {
      key = localStorage.getItem(KEY) || '';
    } catch (e) {
      key = '';  // storage blocked: logged in until the page is closed
    }
  }
  return key ? { 'X-Dash-Key': key } : {};
}

export function setKey(value) {
  key = value;
  try {
    localStorage.setItem(KEY, value);
  } catch (e) {
    // storage blocked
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
  if (lock) locked(lock);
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

// fetch() and reading its answer with `read(res)`, both within `timeout`: a connection can also
// stall halfway the answer. `init.signal` stops it sooner.
async function request(path, init, timeout, read) {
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
    if (!res.ok) throw refused(await jsonOf(res), res.status);
    return await read(res);
  } finally {
    clearTimeout(timer);
    if (signal) signal.removeEventListener('abort', stop);
  }
}

// The fetch options of an API call. Every request that changes something says
// application/json, also without a body: the dashboard refuses changes of any other type,
// the kind another website could send through this browser (docs/web-api.md, Security).
export function requestInit(method, body) {
  const init = { method, cache: 'no-store', headers: keyHeader() };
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
// page waited the whole ten minutes.
export function upload(path, file, onProgress, { method = 'POST', answerMs = 3 * 60 * 1000 } = {}) {
  return new Promise((resolve, reject) => {
    const xhr = new XMLHttpRequest();
    let waiting = null;  // for the answer, once all is sent
    const end = (fn) => (...args) => { clearTimeout(waiting); fn(...args); };
    xhr.open(method, path);
    xhr.setRequestHeader('Content-Type', 'application/octet-stream');
    for (const [name, value] of Object.entries(keyHeader())) xhr.setRequestHeader(name, value);
    xhr.upload.onprogress = (e) => { if (e.lengthComputable && onProgress) onProgress(e.loaded / e.total); };
    xhr.upload.onload = () => {
      waiting = setTimeout(() => {
        xhr.abort();
        reject(new ApiError('The dashboard got the file but did not answer; it may have restarted. Look whether the change is there, and try again if it is not.', 0));
      }, answerMs);
    };
    xhr.onload = end(() => {
      let data = null;
      try { data = JSON.parse(xhr.responseText); } catch (e) { data = null; }
      if (xhr.status >= 200 && xhr.status < 300) resolve(data);
      else reject(refused(data, xhr.status));
    });
    xhr.onerror = end(() => reject(new ApiError('The connection broke off during the upload. Nothing was changed; try again.', 0)));
    xhr.ontimeout = end(() => reject(new ApiError('The upload took too long. Nothing was changed; try again.', 0)));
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
