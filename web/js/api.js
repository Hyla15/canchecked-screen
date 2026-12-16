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

// fetch(), with an error that says what to check when there is no answer.
async function reach(path, init) {
  try {
    return await fetch(path, init);
  } catch (e) {
    throw new ApiError('The dashboard is not reachable. Check the Wi-Fi connection.', 0);
  }
}

// The answer's JSON, or null when it has none.
async function jsonOf(res) {
  try {
    return await res.json();
  } catch (e) {
    return null;
  }
}

// The fetch options of an API call. Every request that changes something says
// application/json, also without a body: the dashboard refuses changes of any other type,
// the kind another website could send through this browser (docs/web-api.md, Security).
export function requestInit(method, body, signal) {
  const init = { method, signal, cache: 'no-store', headers: keyHeader() };
  if (method !== 'GET' && method !== 'HEAD') init.headers['Content-Type'] = 'application/json';
  if (body !== undefined) init.body = typeof body === 'string' ? body : JSON.stringify(body);
  return init;
}

// Calls the API. Throws ApiError with the dashboard's own message when it answers with an
// error, or a "not reachable" message when it does not answer at all.
export async function api(method, path, body, { timeout = 8000 } = {}) {
  const ctrl = new AbortController();
  const timer = setTimeout(() => ctrl.abort(), timeout);
  let res;
  try {
    res = await reach(path, requestInit(method, body, ctrl.signal));
  } finally {
    clearTimeout(timer);
  }
  const data = await jsonOf(res);
  if (!res.ok) throw refused(data, res.status);
  return data;
}

// Uploads a file as the raw request body, with progress (0..1). Resolves to the JSON answer.
export function upload(path, file, onProgress, { method = 'POST' } = {}) {
  return new Promise((resolve, reject) => {
    const xhr = new XMLHttpRequest();
    xhr.open(method, path);
    xhr.setRequestHeader('Content-Type', 'application/octet-stream');
    for (const [name, value] of Object.entries(keyHeader())) xhr.setRequestHeader(name, value);
    xhr.upload.onprogress = (e) => { if (e.lengthComputable && onProgress) onProgress(e.loaded / e.total); };
    xhr.onload = () => {
      let data = null;
      try { data = JSON.parse(xhr.responseText); } catch (e) { data = null; }
      if (xhr.status >= 200 && xhr.status < 300) resolve(data);
      else reject(refused(data, xhr.status));
    };
    xhr.onerror = () => reject(new ApiError('The connection broke off during the upload. Nothing was changed; try again.', 0));
    xhr.ontimeout = () => reject(new ApiError('The upload took too long. Nothing was changed; try again.', 0));
    xhr.timeout = 10 * 60 * 1000;
    xhr.send(file);
  });
}

// Fetches a file as bytes (or text). Throws ApiError like api().
export async function download(path, { as = 'bytes', timeout = 20000 } = {}) {
  const ctrl = new AbortController();
  const timer = setTimeout(() => ctrl.abort(), timeout);
  try {
    const res = await reach(path, requestInit('GET', undefined, ctrl.signal));
    if (!res.ok) throw refused(await jsonOf(res), res.status);
    return as === 'text' ? await res.text() : new Uint8Array(await res.arrayBuffer());
  } finally {
    clearTimeout(timer);
  }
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

// Waits until the dashboard answers again (after a restart).
export async function waitForDashboard({ path = '/api/update', tries = 60, delay = 2000 } = {}) {
  for (let i = 0; i < tries; i++) {
    await new Promise((r) => setTimeout(r, delay));
    try {
      return await api('GET', path, undefined, { timeout: 3000 });
    } catch (e) {
      // still restarting
    }
  }
  throw new ApiError('The dashboard did not come back. Reconnect to its Wi-Fi and reload this page.', 0);
}
