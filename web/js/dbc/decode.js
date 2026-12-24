// Signal decoder in JavaScript, bit-exact with lib/dashcore/src/dashcore/decoder.cpp.
// Used for the sniffer view in the browser and to cross-check the C++ decoder in tests.

/**
 * Positions of a signal's bits, MSB first for Motorola, LSB first for Intel.
 * Returns null for an invalid layout.
 */
export function bitPositions(sig) {
  const { start, len, order } = sig;
  if (!(len >= 1 && len <= 64) || !(start >= 0 && start < 64)) return null;
  const out = [];
  if (order === 'intel') {
    if (start + len - 1 >= 64) return null;
    for (let k = 0; k < len; k++) out.push(start + k);
    return out;
  }
  // Motorola (DBC "sawtooth" numbering): start is the MSB; walk down to bit 0 of the
  // byte, then continue at bit 7 of the next byte.
  let pos = start;
  for (let k = 0; k < len; k++) {
    if (pos < 0 || pos >= 64) return null;
    out.push(pos);
    pos = pos % 8 === 0 ? pos + 15 : pos - 1;
  }
  return out;
}

/**
 * Extracts the raw bits as an unsigned BigInt, or null if the signal does not fit.
 * @param {Uint8Array|number[]} data
 * @param {number} dlc
 */
export function extractBits(data, dlc, sig) {
  if (dlc > 8) return null;
  const pos = bitPositions(sig);
  if (!pos) return null;
  if (Math.max(...pos) >= dlc * 8) return null;
  let v = 0n;
  if (sig.order === 'intel') {
    for (let k = pos.length - 1; k >= 0; k--) {
      const p = pos[k];
      v = (v << 1n) | BigInt((data[p >> 3] >> (p & 7)) & 1);
    }
  } else {
    for (const p of pos) v = (v << 1n) | BigInt((data[p >> 3] >> (p & 7)) & 1);
  }
  return v;
}

/**
 * Whether a frame of `message` has this signal: a multiplexed one only when the switch has its value. That value is compared
 * with the bits as they are, as on the dashboard (decode_table.cpp): without sign, factor or offset.
 */
export function isSelected(data, dlc, message, sig) {
  if (sig.mux?.switch === undefined || sig.mux.switch === null) return true;
  const sw = message.signals.find((s) => s.name === sig.mux.switch);
  const bits = sw ? extractBits(data, dlc, sw) : null;
  return bits !== null && Number(bits) === sig.mux.value;
}

/**
 * Decodes the physical value (raw * factor + offset). Returns null when the signal does
 * not fit in the frame, or when the float in it is not a number or infinite. Min/max are not applied: "[0|0]" means "not specified".
 * @param {Uint8Array|number[]} data
 * @param {number} dlc
 * @param {{start:number,len:number,order:string,signed:boolean,type?:string,factor:number,offset:number}} sig
 * @returns {number|null}
 */
export function decodeSignal(data, dlc, sig) {
  const bits = extractBits(data, dlc, sig);
  if (bits === null) return null;
  const type = sig.type ?? 'int';

  let raw;
  if (type === 'float32' && sig.len === 32) {
    const dv = new DataView(new ArrayBuffer(4));
    dv.setUint32(0, Number(bits));
    raw = dv.getFloat32(0);
  } else if (type === 'float64' && sig.len === 64) {
    const dv = new DataView(new ArrayBuffer(8));
    dv.setBigUint64(0, bits);
    raw = dv.getFloat64(0);
  } else if (sig.signed) {
    raw = Number(BigInt.asIntN(sig.len, bits));
  } else {
    raw = Number(bits);
  }
  const value = raw * sig.factor + sig.offset;
  return Number.isFinite(value) ? value : null;
}

/** Parses "D0 07 00" or "D00700" into bytes. */
export function hexToBytes(hex) {
  const clean = hex.replace(/[^0-9a-fA-F]/g, '');
  const out = new Uint8Array(clean.length / 2);
  for (let i = 0; i < out.length; i++) out[i] = parseInt(clean.substr(i * 2, 2), 16);
  return out;
}
