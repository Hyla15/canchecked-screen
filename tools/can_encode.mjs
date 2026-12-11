// Signal encoder: the reverse of web/js/dbc/decode.js. Used by the mock server to send
// frames of any DBC, and by tests. The dashboard itself never sends CAN frames. Its C++ twin
// is lib/dashcore encoder.h (the bench simulator); test/fixtures/encode_vectors.json keeps
// the two writing the same bytes.

/** Bit positions of a signal, LSB first (as decode.js reads them). Null if invalid. */
function bitPositionsLsbFirst(sig) {
  const { start, len, order } = sig;
  if (!(len >= 1 && len <= 64) || !(start >= 0 && start < 64)) return null;
  const out = [];
  if (order === 'intel') {
    if (start + len - 1 >= 64) return null;
    for (let k = 0; k < len; k++) out.push(start + k);
    return out;
  }
  let pos = start;  // Motorola: start is the MSB
  for (let k = 0; k < len; k++) {
    if (pos < 0 || pos >= 64) return null;
    out.push(pos);
    pos = pos % 8 === 0 ? pos + 15 : pos - 1;
  }
  return out.reverse();
}

/**
 * Writes the physical `value` of `sig` into `bytes` (raw = (value - offset) / factor,
 * rounded and clamped to what the bits can hold). Returns false if the signal does not fit.
 * @param {Uint8Array|number[]} bytes
 */
export function encodeSignal(bytes, sig, value) {
  const pos = bitPositionsLsbFirst(sig);
  if (!pos || Math.max(...pos) >= bytes.length * 8) return false;
  const type = sig.type ?? 'int';
  let raw;
  if (type === 'float32' && sig.len === 32) {
    const dv = new DataView(new ArrayBuffer(4));
    dv.setFloat32(0, (value - sig.offset) / sig.factor);
    raw = BigInt(dv.getUint32(0));
  } else if (type === 'float64' && sig.len === 64) {
    const dv = new DataView(new ArrayBuffer(8));
    dv.setFloat64(0, (value - sig.offset) / sig.factor);
    raw = dv.getBigUint64(0);
  } else {
    const n = BigInt(sig.len);
    const lo = sig.signed ? -(1n << (n - 1n)) : 0n;
    const hi = sig.signed ? (1n << (n - 1n)) - 1n : (1n << n) - 1n;
    let r = BigInt(Math.round((value - sig.offset) / sig.factor));
    if (r < lo) r = lo;
    if (r > hi) r = hi;
    raw = BigInt.asUintN(sig.len, r);
  }
  pos.forEach((p, k) => {
    const bit = Number((raw >> BigInt(k)) & 1n);
    bytes[p >> 3] = (bytes[p >> 3] & ~(1 << (p & 7))) | (bit << (p & 7));
  });
  return true;
}

/** "D0 07" style text of bytes, without spaces, upper case (as GET /api/frames). */
export function bytesToHex(bytes) {
  return [...bytes].map((b) => b.toString(16).toUpperCase().padStart(2, '0')).join('');
}
