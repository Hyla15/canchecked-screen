// The page on another network than the dashboard's own Wi-Fi: what it works out to log in, to start a
// session and to give every request its code. The other side is lib/dashcore/src/dashcore/page_session.h,
// which explains it; docs/web-api.md, Security. test/fixtures/page_session.json has examples that both
// are tested with. Keys, digests and random numbers are lowercase hex texts.

import { hmacSha256, pbkdf2Sha256, sha256Hex, toHex } from '../profile/sha256.js';

const utf8 = (text) => new TextEncoder().encode(text);
const fromHex = (hex) => Uint8Array.from(hex.match(/../g) || [], (two) => parseInt(two, 16));
const hmac = (key, text) => toHex(hmacSha256(fromHex(key), utf8(text)));

// The hash of the password that the dashboard keeps. Slow, on purpose: about half a second on a phone.
// `salt` and `rounds` come with the challenge for logging in.
export function passwordHash(password, { salt, rounds }) {
  return toHex(pbkdf2Sha256(utf8(password), utf8(salt), rounds));
}

// Proves that this device has the password, without telling it.
export const loginProof = (hash, challenge) => hmac(hash, `mx5dash login\n${challenge}`);

// What this device remembers instead of the password or its hash. It never crosses the network.
// `devices` comes with the answer to a right password.
export const deviceSecret = (hash, devices) => hmac(hash, `mx5dash device\n${devices}`);

export const sessionProof = (secret, challenge) => hmac(secret, `mx5dash session\n${challenge}`);
export const sessionKey = (secret, challenge, session) => hmac(secret, `mx5dash key\n${challenge}\n${session}`);

export const CODE_HEADER = 'X-Dash-Code';

// The session of this tab: gives every request a number of its own and the code for it.
export class PageSession {
  constructor(id, key) {
    this.id = id;
    this.key = key;
    this.counter = 0;
  }

  // The CODE_HEADER of a request, as it is on the wire: `uri` is the path with its query,
  // `contentType` its header ("" without one), `hash` the SHA-256 of its content.
  code({ method, uri, contentType = '', hash = EMPTY }) {
    const counter = ++this.counter;
    const code = hmac(this.key, [method, uri, contentType, counter, hash].join('\n'));
    return `${this.id}.${counter}.${hash}.${code}`;
  }
}
const EMPTY = sha256Hex(new Uint8Array(0));
