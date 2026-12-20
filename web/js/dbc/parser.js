// DBC parser (runs in the browser and in Node, no dependencies).
//
// Produces the "signals" layer of a profile (see docs/profile-schema.md). Statements that
// do not matter for decoding (NS_, BA_*, EV_, ...) are skipped. The original file is
// never modified; this only reads it.

const TOP_LEVEL_KEYWORDS = new Set([
  'VERSION', 'NS_', 'BS_', 'BU_', 'BO_', 'SG_', 'CM_', 'BA_DEF_', 'BA_DEF_DEF_', 'BA_',
  'BA_DEF_REL_', 'BA_DEF_DEF_REL_', 'BA_REL_', 'VAL_', 'VAL_TABLE_', 'EV_', 'ENVVAR_DATA_',
  'SGTYPE_', 'SGTYPE_VAL_', 'BA_DEF_SGTYPE_', 'BA_SGTYPE_', 'SIG_TYPE_REF_', 'SIG_GROUP_',
  'SIG_VALTYPE_', 'SIGTYPE_VALTYPE_', 'BO_TX_BU_', 'SG_MUL_VAL_', 'CAT_DEF_', 'CAT_', 'FILTER',
  'BU_SG_REL_', 'BU_EV_REL_', 'BU_BO_REL_', 'NS_DESC_',
]);

// Pseudo message used by some tools for signals that belong to no message.
const INDEPENDENT_SIGNALS_ID = 0xc0000000;

/**
 * Decodes raw file bytes to text. DBC files are often Windows-1252 (e.g. "°" as 0xB0);
 * UTF-8 is tried first.
 * @param {Uint8Array} bytes
 * @returns {string}
 */
export function decodeDbcBytes(bytes) {
  try {
    return new TextDecoder('utf-8', { fatal: true }).decode(bytes);
  } catch {
    return new TextDecoder('windows-1252').decode(bytes);
  }
}

// --- Tokenizer ----------------------------------------------------------------------

const NUMBER_RE = /^[-+]?(?:\d+\.?\d*|\.\d+)(?:[eE][-+]?\d+)?/;

function tokenize(text) {
  const tokens = [];
  let i = 0;
  let line = 1;
  let lineStart = 0;
  const n = text.length;

  while (i < n) {
    const c = text[i];
    if (c === '\n') { line++; i++; lineStart = i; continue; }
    if (c === ' ' || c === '\t' || c === '\r' || c === '\f' || c === '\v' || c === '﻿') { i++; continue; }

    const tok = { line, col: i - lineStart, type: '', value: '' };

    if (c === '"') {
      // String; a quote inside is escaped as \" and a backslash as \\. May span lines.
      let s = '';
      i++;
      while (i < n && text[i] !== '"') {
        if (text[i] === '\\' && i + 1 < n && (text[i + 1] === '"' || text[i + 1] === '\\')) {
          s += text[i + 1];
          i += 2;
          continue;
        }
        if (text[i] === '\n') { line++; lineStart = i + 1; }
        s += text[i++];
      }
      i++; // closing quote
      tok.type = 'string';
      tok.value = s.replace(/\r\n/g, '\n');
    } else if (/[A-Za-z_]/.test(c)) {
      let j = i + 1;
      while (j < n && /[A-Za-z0-9_]/.test(text[j])) j++;
      tok.type = 'ident';
      tok.value = text.slice(i, j);
      i = j;
    } else if (/[0-9.]/.test(c) || ((c === '-' || c === '+') && /[0-9.]/.test(text[i + 1] ?? ''))) {
      const m = NUMBER_RE.exec(text.slice(i, i + 64));
      tok.type = 'number';
      tok.value = m ? m[0] : c;
      i += m ? m[0].length : 1;
    } else {
      tok.type = 'punct';
      tok.value = c;
      i++;
    }
    tokens.push(tok);
  }
  return tokens;
}

// --- Cursor -------------------------------------------------------------------------

class Cursor {
  constructor(tokens) {
    this.t = tokens;
    this.i = 0;
  }
  peek(k = 0) { return this.t[this.i + k]; }
  next() { return this.t[this.i++]; }
  done() { return this.i >= this.t.length; }
  isPunct(v) { const t = this.peek(); return !!t && t.type === 'punct' && t.value === v; }
  isType(type) { const t = this.peek(); return !!t && t.type === type; }
  expectPunct(v) {
    const t = this.next();
    if (!t || t.type !== 'punct' || t.value !== v) throw syntaxError(t, `expected '${v}'`);
    return t;
  }
  expectNumber() {
    const t = this.next();
    if (!t || t.type !== 'number') throw syntaxError(t, 'expected a number');
    return Number(t.value);
  }
  expectIdent() {
    const t = this.next();
    if (!t || t.type !== 'ident') throw syntaxError(t, 'expected a name');
    return t.value;
  }
  expectString() {
    const t = this.next();
    if (!t || t.type !== 'string') throw syntaxError(t, 'expected a string');
    return t.value;
  }
  // True if the current token is a statement keyword that is the first token on its line.
  atStatement() {
    const t = this.peek();
    const prev = this.t[this.i - 1];
    return !!t && t.type === 'ident' && TOP_LEVEL_KEYWORDS.has(t.value) && (!prev || prev.line < t.line);
  }
  // Skips to just after the next ';', or stops before the next statement keyword.
  skipStatement() {
    while (!this.done()) {
      if (this.isPunct(';')) { this.i++; return; }
      this.i++;
      if (this.atStatement()) return;
    }
  }
}

function syntaxError(tok, msg) {
  const where = tok ? `line ${tok.line}` : 'end of file';
  const e = new Error(`DBC syntax error at ${where}: ${msg}`);
  e.line = tok ? tok.line : null;
  return e;
}

// --- Statements ---------------------------------------------------------------------

function canKey(id, ext) {
  return `${ext ? 'x' : 's'}${id}`;
}

function parseMessageId(raw) {
  // Bit 31 marks an extended (29-bit) identifier.
  const n = raw >>> 0;
  if (n === INDEPENDENT_SIGNALS_ID) return { id: n, ext: true, independent: true };
  if (n & 0x80000000) return { id: n & 0x1fffffff, ext: true, independent: false };
  return { id: n, ext: false, independent: false };
}

function parseMessage(cur, tok) {
  // BO_ id name: dlc transmitter
  cur.next();
  const { id, ext, independent } = parseMessageId(cur.expectNumber());
  const name = cur.expectIdent();
  cur.expectPunct(':');
  const dlc = cur.expectNumber();
  const txTok = cur.peek();
  const tx = txTok && txTok.type === 'ident' && txTok.line === tok.line ? cur.next().value : '';
  return {
    independent,
    id, ext, name, dlc,
    tx: tx === 'Vector__XXX' ? '' : tx,
    mode: 'broadcast',
    comment: null,
    signals: [],
  };
}

// The signal, or null (with a warning) when the dashboard cannot receive it.
function parseSignal(cur, warnings) {
  // SG_ name [mux] : start|len@order sign (factor,offset) [min|max] "unit" receivers
  const sgTok = cur.next();
  const name = cur.expectIdent();
  let mux = null;
  if (!cur.isPunct(':')) {
    const m = cur.expectIdent();
    const match = /^(?:(M)|m(\d+)(M?))$/.exec(m);
    if (!match) throw syntaxError(sgTok, `invalid multiplexer indicator '${m}' for ${name}`);
    if (match[1]) {
      mux = { role: 'multiplexor' };
    } else {
      mux = { switch: null, value: Number(match[2]) };
      if (match[3]) {
        mux.alsoMultiplexor = true;
        warnings.push(`Signal ${name}: extended multiplexing is only partly supported.`);
      }
    }
  }
  cur.expectPunct(':');
  const start = cur.expectNumber();
  cur.expectPunct('|');
  const len = cur.expectNumber();
  cur.expectPunct('@');
  const orderTok = cur.next();
  if (!orderTok || orderTok.type !== 'number' || (orderTok.value !== '0' && orderTok.value !== '1')) {
    throw syntaxError(orderTok, `invalid byte order for ${name}`);
  }
  const signTok = cur.next();
  if (!signTok || signTok.type !== 'punct' || (signTok.value !== '+' && signTok.value !== '-')) {
    throw syntaxError(signTok, `invalid sign for ${name}`);
  }
  cur.expectPunct('(');
  const factor = cur.expectNumber();
  cur.expectPunct(',');
  const offset = cur.expectNumber();
  cur.expectPunct(')');
  cur.expectPunct('[');
  const min = cur.expectNumber();
  cur.expectPunct('|');
  const max = cur.expectNumber();
  cur.expectPunct(']');
  const unit = cur.expectString();
  const receivers = [];
  while (!cur.done() && cur.peek().line === sgTok.line) {
    const t = cur.next();
    if (t.type === 'ident' && t.value !== 'Vector__XXX') receivers.push(t.value);
  }
  if (len < 1) throw syntaxError(sgTok, `invalid length ${len} for ${name}`);
  if (start < 0) throw syntaxError(sgTok, `invalid start bit ${start} for ${name}`);
  // Outside the 8 bytes of a classic CAN frame: a CAN FD message, or a mistake in one signal.
  if (len > 64 || start > 63) {
    warnings.push(`Signal ${name} at line ${sgTok.line} is left out: it does not fit in 8 bytes (start bit ${start}, ${len} bits). The dashboard does not receive CAN FD.`);
    return null;
  }

  // [0|0] means "range not specified": never use it to clamp values.
  const noRange = min === 0 && max === 0;
  return {
    name,
    start,
    len,
    order: orderTok.value === '1' ? 'intel' : 'motorola',
    signed: signTok.value === '-',
    type: 'int',
    factor,
    offset,
    min: noRange ? null : min,
    max: noRange ? null : max,
    unit,
    mux,
    comment: null,
    values: null,
    bits: null,
    receivers,
  };
}

// Handles every statement except BO_ and SG_. Collects comments, value tables and value
// types for later; returns nothing.
function parseOtherStatement(cur, tok, out) {
  switch (tok.value) {
    case 'VERSION':
      cur.next();
      if (cur.isType('string')) out.version = cur.next().value;
      return;

    case 'NS_': {
      // "NS_ :" followed by an indented list of keywords, no terminator.
      cur.next();
      while (!cur.done()) {
        const t = cur.peek();
        if (t.line !== tok.line && t.col === 0) return;
        cur.next();
      }
      return;
    }

    case 'BS_':
    case 'BU_':
      // Single line, no terminator.
      cur.next();
      while (!cur.done() && cur.peek().line === tok.line) cur.next();
      return;

    case 'CM_': {
      cur.next();
      if (cur.isType('string')) {
        cur.next(); // network comment: not used
      } else if (cur.isType('ident')) {
        const kind = cur.next().value;
        if (kind === 'BO_') {
          const { id, ext } = parseMessageId(cur.expectNumber());
          out.comments.push({ kind: 'msg', key: canKey(id, ext), text: cur.expectString() });
        } else if (kind === 'SG_') {
          const { id, ext } = parseMessageId(cur.expectNumber());
          const sig = cur.expectIdent();
          out.comments.push({ kind: 'sig', key: canKey(id, ext), sig, text: cur.expectString() });
        }
      }
      cur.skipStatement();
      return;
    }

    case 'VAL_': {
      cur.next();
      if (!cur.isType('number')) { cur.skipStatement(); return; } // environment variable
      const { id, ext } = parseMessageId(cur.expectNumber());
      const sig = cur.expectIdent();
      const values = {};
      while (cur.isType('number')) {
        const v = Number(cur.next().value);
        values[String(v)] = cur.isType('string') ? cur.next().value : '';
      }
      cur.skipStatement();
      out.values.push({ key: canKey(id, ext), sig, values });
      return;
    }

    case 'SIG_VALTYPE_': {
      cur.next();
      const { id, ext } = parseMessageId(cur.expectNumber());
      const sig = cur.expectIdent();
      if (cur.isPunct(':')) cur.next();
      const vt = cur.expectNumber();
      cur.skipStatement();
      out.valTypes.push({ key: canKey(id, ext), sig, vt });
      return;
    }

    case 'SG_MUL_VAL_':
      cur.next();
      out.extendedMux = true;
      cur.skipStatement();
      return;

    default:
      cur.next();
      // Known statements we do not need (EV_, BA_*, BO_TX_BU_, VAL_TABLE_, ...) end with ';'.
      if (TOP_LEVEL_KEYWORDS.has(tok.value)) cur.skipStatement();
      return;
  }
}

/**
 * Parses DBC text.
 * @param {string} text
 * @returns {{version: string, messages: object[], warnings: string[]}}
 */
export function parseDbc(text) {
  const cur = new Cursor(tokenize(text));
  const warnings = [];
  const messages = [];
  const byKey = new Map();
  const out = { version: '', comments: [], values: [], valTypes: [], extendedMux: false };
  let current = null;

  while (!cur.done()) {
    const tok = cur.peek();
    if (tok.type !== 'ident') { cur.next(); continue; }

    if (tok.value === 'BO_') {
      // Message definitions must be correct: syntax errors here are fatal.
      const m = parseMessage(cur, tok);
      if (m.independent) {
        current = m; // signals are parsed but not kept
        continue;
      }
      const key = canKey(m.id, m.ext);
      if (byKey.has(key)) warnings.push(`Message ${m.name}: duplicate identifier ${m.id}.`);
      delete m.independent;
      byKey.set(key, m);
      messages.push(m);
      current = m;
      continue;
    }

    if (tok.value === 'SG_') {
      if (!current) throw syntaxError(tok, 'signal outside a message');
      const sig = parseSignal(cur, warnings);
      if (sig) current.signals.push(sig);
      continue;
    }

    // Anything else ends the current message. Unreadable statements are skipped.
    current = null;
    const startIndex = cur.i;
    try {
      parseOtherStatement(cur, tok, out);
    } catch (e) {
      warnings.push(`Skipped unreadable ${tok.value} statement at line ${tok.line}: ${e.message}`);
      cur.i = startIndex + 1;
      cur.skipStatement();
    }
    if (cur.i === startIndex) cur.next(); // always make progress
  }

  const findSignal = (key, name) => byKey.get(key)?.signals.find((s) => s.name === name);

  for (const c of out.comments) {
    if (c.kind === 'msg') {
      const m = byKey.get(c.key);
      if (m) m.comment = c.text;
    } else {
      const s = findSignal(c.key, c.sig);
      if (s) {
        s.comment = c.text;
        s.bits = extractBitDescriptions(c.text);
      }
    }
  }
  for (const v of out.values) {
    const s = findSignal(v.key, v.sig);
    if (s) s.values = v.values;
  }
  for (const v of out.valTypes) {
    const s = findSignal(v.key, v.sig);
    if (!s) continue;
    if (v.vt === 1) s.type = 'float32';
    else if (v.vt === 2) s.type = 'float64';
  }

  // Link multiplexed signals to the multiplexor of their message.
  for (const m of messages) {
    const muxer = m.signals.find((s) => s.mux?.role === 'multiplexor' || s.mux?.alsoMultiplexor);
    for (const s of m.signals) {
      if (!s.mux || s.mux.role === 'multiplexor') continue;
      if (!muxer || muxer === s) {
        warnings.push(`Signal ${s.name} in ${m.name}: multiplexed, but the message has no multiplexor.`);
        s.mux = null;
      } else {
        s.mux = { switch: muxer.name, value: s.mux.value };
      }
    }
  }
  if (out.extendedMux) {
    warnings.push('Extended multiplexing (SG_MUL_VAL_) is not supported; simple multiplexing is used.');
  }

  return { version: out.version, messages, warnings };
}

/**
 * Reads bit descriptions from a comment such as
 *   "0 - Oil Temperature\n1 - Oil Pressure"  or  "bit 3: Lambda".
 * Returns null unless at least two lines look like bit descriptions.
 * @param {string|null} comment
 * @returns {Record<string,string>|null}
 */
export function extractBitDescriptions(comment) {
  if (!comment) return null;
  const bits = {};
  let count = 0;
  for (const line of comment.split(/\r?\n/)) {
    // The text after it is cut off with trim(): as part of the pattern, a long row of spaces
    // keeps the browser busy for seconds.
    const m = /^\s*(?:bit\s*)?(\d{1,2})\s*[-:=]/i.exec(line);
    const text = m ? line.slice(m[0].length).trim() : '';
    if (text && Number(m[1]) < 64) {
      bits[String(Number(m[1]))] = text;
      count++;
    }
  }
  return count >= 2 ? bits : null;
}

/**
 * Converts a parsed DBC to the "signals" layer of a profile (schema 1).
 * @param {{messages: object[]}} dbc
 */
export function toSignalsLayer(dbc) {
  return {
    schema: 1,
    messages: dbc.messages.map((m) => ({
      id: m.id,
      ext: m.ext,
      name: m.name,
      dlc: m.dlc,
      tx: m.tx,
      mode: m.mode,
      comment: m.comment,
      signals: m.signals.map((s) => ({
        name: s.name,
        start: s.start,
        len: s.len,
        order: s.order,
        signed: s.signed,
        type: s.type,
        factor: s.factor,
        offset: s.offset,
        min: s.min,
        max: s.max,
        unit: s.unit,
        mux: s.mux,
        comment: s.comment,
        values: s.values,
        bits: s.bits,
      })),
    })),
  };
}
