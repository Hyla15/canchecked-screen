// A device on another network than the dashboard's own Wi-Fi, for the tests of the mock server's rules:
// it logs in and gives its requests their codes as the page does, and can also send them again or changed.

import { deviceSecret, loginProof, passwordHash } from '../../web/js/model/page_session.js';
import { openSession, withCode } from '../../tools/coded_fetch.mjs';

// The options of a fetch: a change has JSON, unless `body` is bytes.
export function options(method, body) {
  const bytes = body instanceof Uint8Array;
  return {
    method, headers: method === 'GET' ? {} : { 'Content-Type': bytes ? 'application/octet-stream' : 'application/json' },
    body: body === undefined || bytes ? body : JSON.stringify(body),
  };
}

// Not the one that startDashboard() gives the page, which keeps what the page asked.
const real = globalThis.fetch;
const post = (url, body) => real(url, options('POST', body));

// The dashboard's answer to logging in, with what the device then knows: { status, answer, hash, secret, sent }.
export async function logIn(base, password) {
  const { challenge, salt, rounds } = await (await post(`${base}/api/login/challenge`)).json();
  const hash = passwordHash(password, { salt, rounds });
  const sent = { challenge, proof: loginProof(hash, challenge) };
  const res = await post(`${base}/api/login`, sent);
  const answer = await res.json();
  return { status: res.status, answer, hash, sent, secret: answer.devices ? deviceSecret(hash, answer.devices) : '' };
}

// The challenge that comes with the refusal of a request without a code.
export const challengeOf = async (base) => (await (await real(`${base}/api/info`)).json()).challenge;

export class Device {
  static async start(base, secret) {
    const device = new Device();
    device.base = base;
    device.session = await openSession(base, secret, await challengeOf(base), real);
    return device;
  }

  // A request with its code, to send later, again, or changed.
  make(method, path, body) {
    return { path, init: withCode(this.session, path, options(method, body)) };
  }

  send({ path, init }) {
    return real(this.base + path, init);
  }

  ask(method, path, body) {
    return this.send(this.make(method, path, body));
  }
}
