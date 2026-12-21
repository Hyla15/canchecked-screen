// SHA-256 (FIPS 180-4), HMAC-SHA256 (RFC 2104) and PBKDF2-HMAC-SHA256 (RFC 8018), in plain
// JavaScript. The page cannot use crypto.subtle: browsers offer it only in a secure context (https
// or localhost), and the dashboard serves the page over http on its network address. Used for the
// checksum of a DBC file (profiles) and for logging in from another network without sending the
// password (pages/login.js, dash::LoginChallenges). test/js/sha256.test.mjs compares every
// function with Node's own crypto.

const K = new Uint32Array([
  0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
  0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
  0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
  0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
  0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
  0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
  0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
  0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
]);
const IV = [0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19];
const BLOCK = 64;

// One block of 64 bytes of `bytes` from `off` into the state `h` (8 words). `w`: 64 words to work in.
function compress(h, w, bytes, off) {
  for (let i = 0; i < 16; i++, off += 4) {
    w[i] = (bytes[off] << 24) | (bytes[off + 1] << 16) | (bytes[off + 2] << 8) | bytes[off + 3];
  }
  for (let i = 16; i < 64; i++) {
    const x = w[i - 15];
    const y = w[i - 2];
    const s0 = ((x >>> 7) | (x << 25)) ^ ((x >>> 18) | (x << 14)) ^ (x >>> 3);
    const s1 = ((y >>> 17) | (y << 15)) ^ ((y >>> 19) | (y << 13)) ^ (y >>> 10);
    w[i] = (w[i - 16] + s0 + w[i - 7] + s1) | 0;
  }
  let a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], k = h[7];
  for (let i = 0; i < 64; i++) {
    const s1 = ((e >>> 6) | (e << 26)) ^ ((e >>> 11) | (e << 21)) ^ ((e >>> 25) | (e << 7));
    const t1 = (k + s1 + ((e & f) ^ (~e & g)) + K[i] + w[i]) | 0;
    const s0 = ((a >>> 2) | (a << 30)) ^ ((a >>> 13) | (a << 19)) ^ ((a >>> 22) | (a << 10));
    const t2 = (s0 + ((a & b) ^ (a & c) ^ (b & c))) | 0;
    k = g; g = f; f = e; e = (d + t1) | 0;
    d = c; c = b; b = a; a = (t1 + t2) | 0;
  }
  h[0] += a; h[1] += b; h[2] += c; h[3] += d;
  h[4] += e; h[5] += f; h[6] += g; h[7] += k;
}

// The 32 bytes of the state `h` into `out` from `off`.
function putDigest(h, out, off = 0) {
  for (let i = 0; i < 8; i++) {
    const v = h[i];
    out[off + 4 * i] = v >>> 24;
    out[off + 4 * i + 1] = v >>> 16;
    out[off + 4 * i + 2] = v >>> 8;
    out[off + 4 * i + 3] = v;
  }
  return out;
}

// The digest of `data` hashed on from the state `h`, which has taken `before` bytes already (whole
// blocks). `h` is used up.
function finish(h, w, data, before) {
  const n = data.length;
  const whole = n - (n % BLOCK);
  for (let off = 0; off < whole; off += BLOCK) compress(h, w, data, off);
  const tail = new Uint8Array(n - whole < BLOCK - 8 ? BLOCK : 2 * BLOCK);
  tail.set(data.subarray(whole));
  tail[n - whole] = 0x80;
  const bits = (before + n) * 8;
  const view = new DataView(tail.buffer);
  view.setUint32(tail.length - 8, Math.floor(bits / 2 ** 32));
  view.setUint32(tail.length - 4, bits >>> 0);
  for (let off = 0; off < tail.length; off += BLOCK) compress(h, w, tail, off);
  return putDigest(h, new Uint8Array(32));
}

export function sha256(data) {
  return finish(new Uint32Array(IV), new Uint32Array(64), data, 0);
}

/** @param {Uint8Array} bytes @returns {string} the digest as 64 lowercase hex digits */
export function sha256Hex(bytes) {
  return toHex(sha256(bytes));
}

// The states after the key's inner and outer pad: every HMAC with this key starts from them.
function hmacStates(key) {
  const k = key.length > BLOCK ? sha256(key) : key;
  const w = new Uint32Array(64);
  const pad = new Uint8Array(BLOCK);
  const inner = new Uint32Array(IV);
  const outer = new Uint32Array(IV);
  for (let i = 0; i < BLOCK; i++) pad[i] = (k[i] || 0) ^ 0x36;
  compress(inner, w, pad, 0);
  for (let i = 0; i < BLOCK; i++) pad[i] = (k[i] || 0) ^ 0x5c;
  compress(outer, w, pad, 0);
  return { inner, outer, w };
}

function hmacWith({ inner, outer, w }, data) {
  return finish(new Uint32Array(outer), w, finish(new Uint32Array(inner), w, data, BLOCK), BLOCK);
}

export function hmacSha256(key, data) {
  return hmacWith(hmacStates(key), data);
}

// `length` bytes of PBKDF2 with HMAC-SHA256. Every round hashes 32 bytes after a pad of 64, which
// fits in one block: the block is set up once, so a round costs two compressions.
export function pbkdf2Sha256(password, salt, rounds, length = 32) {
  const states = hmacStates(password);
  const { inner, outer, w } = states;
  const out = new Uint8Array(length);
  const h = new Uint32Array(8);
  const block = new Uint8Array(BLOCK);  // a digest, then the padding of 64 + 32 bytes
  block[32] = 0x80;
  block[62] = ((BLOCK + 32) * 8) >>> 8;
  block[63] = ((BLOCK + 32) * 8) & 0xff;
  const first = new Uint8Array(salt.length + 4);
  first.set(salt);
  for (let n = 1, done = 0; done < length; n++, done += 32) {
    new DataView(first.buffer).setUint32(salt.length, n);
    const t = hmacWith(states, first);
    block.set(t);
    for (let i = 1; i < rounds; i++) {
      h.set(inner);
      compress(h, w, block, 0);
      putDigest(h, block);
      h.set(outer);
      compress(h, w, block, 0);
      putDigest(h, block);
      for (let j = 0; j < 32; j++) t[j] ^= block[j];
    }
    out.set(t.subarray(0, Math.min(32, length - done)), done);
  }
  return out;
}

export function toHex(bytes) {
  let s = '';
  for (const b of bytes) s += b.toString(16).padStart(2, '0');
  return s;
}

const utf8 = (text) => new TextEncoder().encode(text);

// What logging in sends instead of the password, for the dashboard's answer to POST
// /api/login/challenge: HMAC-SHA256 of the challenge's hex text, keyed with the hash the
// dashboard keeps of the password (PBKDF2-HMAC-SHA256 with the salt's hex text, 32 bytes).
export function loginAnswer(password, { challenge, salt, rounds }) {
  return toHex(hmacSha256(pbkdf2Sha256(utf8(password), utf8(salt), rounds), utf8(challenge)));
}
