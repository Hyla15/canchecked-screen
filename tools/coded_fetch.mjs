// fetch() for a dashboard that is reached over another network than its own Wi-Fi, with the code that
// every request needs there (docs/web-api.md, Security). For the bench tools and the tests; the page has
// its own in web/js/api.js.

import { CODE_HEADER, PageSession, sessionKey, sessionProof } from '../web/js/model/page_session.js';
import { sha256Hex } from '../web/js/profile/sha256.js';

// Starts a session with the dashboard at `base` ("http://192.168.1.57"). `secret`: what a device keeps
// after logging in; `challenge`: from the dashboard's refusal of a request without a session. `ask`: the
// fetch to do it with.
export async function openSession(base, secret, challenge, ask = fetch) {
  const res = await ask(`${base}/api/session`, {
    method: 'POST', headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ challenge, proof: sessionProof(secret, challenge) }),
  });
  const { session, error } = await res.json();
  if (!session) throw new Error(`POST /api/session: ${res.status} ${error || ''}`);
  return new PageSession(session, sessionKey(secret, challenge, session));
}

// The options `init` of a fetch of `path`, with its code.
export function withCode(session, path, init = {}) {
  const { method = 'GET', headers = {}, body } = init;
  const bytes = typeof body === 'string' ? new TextEncoder().encode(body) : body;
  const code = session.code({
    method, uri: path, contentType: headers['Content-Type'], hash: bytes ? sha256Hex(bytes) : undefined,
  });
  return { ...init, headers: { ...headers, [CODE_HEADER]: code } };
}

// A fetch of the dashboard's paths, which starts a session when it needs one. Without a `secret` it
// is a plain one, for the dashboard's own Wi-Fi.
export function codedFetch(base, secret) {
  let session = null;
  return async (path, init = {}) => {
    const send = () => fetch(base + path, session ? withCode(session, path, init) : init);
    const res = await send();
    if (res.status !== 401 || !secret) return res;
    const { challenge } = await res.json();
    session = await openSession(base, secret, challenge);
    return send();
  };
}
