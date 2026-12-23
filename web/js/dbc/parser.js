// DBC parser (runs in the browser and in Node, no dependencies).
//
// Produces the "signals" layer of a profile (see docs/profile-schema.md). Statements that
// do not matter for decoding (NS_, BA_*, EV_, ...) are skipped. The original file is
// never modified; this only reads it.
//
// It reads line by line. A line that cannot be read costs that line only (for one that starts a
// message: its signals too, as nobody knows what message they are in), and is reported. A file that
// stops halfway is refused: what is missing can change the meaning of what is there.

import { idText } from './can_id.js';

// What a line of a DBC starts with.
const KEYWORDS = new Set([
  'VERSION', 'NS_', 'BS_', 'BU_', 'BO_', 'SG_', 'CM_', 'BA_DEF_', 'BA_DEF_DEF_', 'BA_',
  'BA_DEF_REL_', 'BA_DEF_DEF_REL_', 'BA_REL_', 'VAL_', 'VAL_TABLE_', 'EV_', 'ENVVAR_DATA_',
  'SGTYPE_', 'SGTYPE_VAL_', 'BA_DEF_SGTYPE_', 'BA_SGTYPE_', 'SIG_TYPE_REF_', 'SIG_GROUP_',
  'SIG_VALTYPE_', 'SIGTYPE_VALTYPE_', 'BO_TX_BU_', 'SG_MUL_VAL_', 'CAT_DEF_', 'CAT_', 'FILTER',
  'BU_SG_REL_', 'BU_EV_REL_', 'BU_BO_REL_', 'NS_DESC_',
]);

// The first line of a statement, strict enough that a line of a comment ("BO_ is a message") is none.
const STATEMENT = new RegExp(`^\\s*(?:${[
  'BO_\\s+\\d+\\s+[^\\s:]+\\s*:', 'SG_\\s+[^\\s:]+\\s*(?:[mM]\\d*M?\\s*)?:\\s*\\d+\\s*\\|', 'CM_\\s+(?:"|(?:BU|BO|SG|EV)_\\s)',
  'VAL_\\s+\\d+\\s+[^\\s"]+\\s+-?\\d', 'VAL_TABLE_\\s+[^\\s"]+\\s+-?\\d', 'SIG_VALTYPE_\\s+\\d+\\s', 'SG_MUL_VAL_\\s+\\d+\\s',
  'SIG_GROUP_\\s+\\d+\\s', 'BO_TX_BU_\\s+\\d+\\s*:', 'EV_\\s+[^\\s:]+\\s*:', 'BA_\\s+"', 'BA_DEF_[A-Z_]*\\s+(?:"|[A-Z]+_\\s)',
].join('|')})`);

// Pseudo message used by some tools for signals that belong to no message.
const INDEPENDENT_SIGNALS_ID = 0xc0000000;

const MAX_NAME = 128;    // characters, as long as a tool lets them get
const MAX_UNIT = 64;
const MAX_BYTES = 64;    // the longest CAN message there is (CAN FD)
const MAX_DOUBTFUL = 1000;
const MAX_NOTES = 40;    // more than anybody reads

// "utf-16le" or "utf-16be" for text of two bytes a character, or ''. Without the mark at its start
// the zeros tell: a DBC is mostly English letters.
function utf16Kind(bytes) {
  if (bytes[0] === 0xff && bytes[1] === 0xfe) return 'utf-16le';
  if (bytes[0] === 0xfe && bytes[1] === 0xff) return 'utf-16be';
  const n = Math.min(bytes.length, 400) & ~1;
  const zeros = [0, 0];
  for (let i = 0; i < n; i++) if (bytes[i] === 0) zeros[i & 1]++;
  if (n < 4 || Math.max(...zeros) < n * 0.4 || Math.min(...zeros) > n * 0.05) return '';
  return zeros[1] > zeros[0] ? 'utf-16le' : 'utf-16be';
}

/**
 * Decodes raw file bytes to text. DBC files are often Windows-1252 (e.g. "°" as 0xB0), and now and
 * then UTF-16; UTF-8 is tried first.
 * @param {Uint8Array} bytes
 * @returns {string}
 */
export function decodeDbcBytes(bytes) {
  const utf16 = utf16Kind(bytes);
  if (utf16) return new TextDecoder(utf16).decode(bytes);
  try {
    return new TextDecoder('utf-8', { fatal: true }).decode(bytes);
  } catch {
    return new TextDecoder('windows-1252').decode(bytes);
  }
}

// ---- one line --------------------------------------------------------------------------------------

const NAME = /[^\s:"]+/y;
const NUMBER = /[-+]?(?:\d+\.?\d*|\.\d+)(?:[eE][-+]?\d+)?/y;
const WORD = /\S+/y;

/** What is wrong with a line. `cut`: it just stops, so it may be the end of a file that was cut off. */
class LineError extends Error {
  constructor(message, cut = false) {
    super(message);
    this.cut = cut;
  }
}

// Reads a line from left to right.
class LineReader {
  constructor(text) {
    this.text = text;
    this.at = 0;
  }
  skipSpace() {
    while (this.at < this.text.length && /\s/.test(this.text[this.at])) this.at++;
  }
  done() {
    this.skipSpace();
    return this.at >= this.text.length;
  }
  /** The next piece that fits `pattern` (sticky), or '' when `what` is not given and it is not there. */
  take(pattern, what = '') {
    this.skipSpace();
    pattern.lastIndex = this.at;
    const m = pattern.exec(this.text);
    if (!m) {
      if (!what) return '';
      throw new LineError(`expected ${what}`, this.done());
    }
    this.at += m[0].length;
    return m[0];
  }
  isNext(c) {
    this.skipSpace();
    return this.text[this.at] === c;
  }
  expect(c) {
    if (!this.isNext(c)) throw new LineError(`expected '${c}'`, this.done());
    this.at++;
  }
  number(what = 'a number') {
    const v = Number(this.take(NUMBER, what));
    if (!Number.isFinite(v)) throw new LineError(`expected ${what} that is not endless`);
    return v;
  }
  /** What is left until `c`, which is taken too. */
  until(c) {
    const end = this.text.indexOf(c, this.at);
    if (end < 0) throw new LineError(`expected '${c}'`, true);
    const s = this.text.slice(this.at, end);
    this.at = end + 1;
    return s;
  }
}

const unescape = (s) => s.replace(/\\(["\\])/g, '$1');

// ---- statements ------------------------------------------------------------------------------------

const canKey = (id, ext) => `${ext ? 'x' : 's'}${id}`;

// The identifier as a DBC writes it: bit 31 marks an extended (29-bit) one. A number too long for a
// standard one is extended as well, also without the mark (`unmarked`). null: no CAN identifier.
function parseMessageId(text) {
  const raw = /^\d{1,10}$/.test(text) ? Number(text) : NaN;
  if (raw === INDEPENDENT_SIGNALS_ID) return { id: raw, ext: true, independent: true };
  const marked = raw >= 0x80000000;
  const id = marked ? raw - 0x80000000 : raw;
  if (!(id <= 0x1fffffff)) return null;
  return { id, ext: marked || id > 0x7ff, unmarked: !marked && id > 0x7ff };
}

// BO_ id name: dlc transmitter
function parseMessage(line) {
  line.take(WORD);
  const text = line.take(WORD, 'the identifier of the message');
  const ident = parseMessageId(text);
  if (!ident) throw new LineError(`${text.slice(0, 20)} is not a CAN identifier`, line.done());
  const name = line.take(NAME, 'the name of the message');
  if (name.length > MAX_NAME) throw new LineError('the name is too long');
  line.expect(':');
  const dlc = line.number('the length of the message');
  if (!Number.isInteger(dlc) || dlc < 0 || dlc > MAX_BYTES) throw new LineError(`a message of ${dlc} bytes does not exist`);
  const tx = line.take(WORD);
  return {
    ...ident, name, dlc,
    tx: tx === 'Vector__XXX' || !/^[\p{L}_]/u.test(tx) ? '' : tx,
    mode: 'broadcast',
    comment: null,
    signals: [],
  };
}

// The range of a signal is only a hint: one that cannot be read (or [0|0]: "not specified") is none.
function parseRange(line) {
  line.expect('[');
  const [min, max] = [line.until('|'), line.until(']')].map((s) => (s.trim() ? Number(s) : NaN));
  return !Number.isFinite(min) || !Number.isFinite(max) || (min === 0 && max === 0) ? { min: null, max: null } : { min, max };
}

// The last quote of the line ends the unit, as nothing after it has any: "5"" is five inches.
function parseUnit(line) {
  line.expect('"');
  const end = line.text.lastIndexOf('"');
  if (end < line.at) throw new LineError('the unit has no quote at its end', true);
  const unit = unescape(line.text.slice(line.at, end)).slice(0, MAX_UNIT);
  line.at = end + 1;
  return unit;
}

// The signal, or null (with a note) when the dashboard cannot receive it.
function parseSignal(line, no, note) {
  // SG_ name [mux] : start|len@order sign (factor,offset) [min|max] "unit" receivers
  line.take(WORD);
  const name = line.take(NAME, 'the name of the signal');
  if (name.length > MAX_NAME) throw new LineError('the name is too long');
  const mark = line.take(NAME);
  let mux = null;
  if (mark) {
    const m = /^(?:M|m(\d{1,9})(M?))$/.exec(mark);
    if (!m) throw new LineError(`'${mark.slice(0, 40)}' after the name ${name} means nothing (a name has no spaces)`, line.done());
    mux = m[1] === undefined ? { role: 'multiplexor' } : { switch: null, value: Number(m[1]), ...(m[2] ? { alsoMultiplexor: true } : {}) };
  }
  line.expect(':');
  const start = line.number('the start bit');
  line.expect('|');
  const len = line.number('the length');
  line.expect('@');
  const order = line.take(/\S/y, 'the byte order');
  if (order !== '0' && order !== '1') throw new LineError(`invalid byte order for ${name}`);
  const sign = line.take(/\S/y, 'the sign');
  if (sign !== '+' && sign !== '-') throw new LineError(`invalid sign for ${name}`);
  line.expect('(');
  const factor = line.number('the factor');
  line.expect(',');
  const offset = line.number('the offset');
  if (line.isNext(',')) throw new LineError('a comma in the factor or the offset (0.1 has a point)');
  line.expect(')');
  const range = parseRange(line);
  const unit = parseUnit(line);
  const receivers = line.text.slice(line.at).split(/[\s,]+/).filter((r) => /^[\p{L}_]/u.test(r) && r !== 'Vector__XXX');
  if (!Number.isInteger(len) || len < 1) throw new LineError(`invalid length ${len} for ${name}`);
  if (!Number.isInteger(start) || start < 0) throw new LineError(`invalid start bit ${start} for ${name}`);
  // Outside the 8 bytes of a classic CAN frame: a CAN FD message, or a mistake in one signal.
  if (len > 64 || start > 63) {
    note(`Signal ${name} at line ${no} is left out: it does not fit in 8 bytes (start bit ${start}, ${len} bits). The dashboard does not receive CAN FD.`);
    return null;
  }
  return {
    name, start, len,
    order: order === '1' ? 'intel' : 'motorola',
    signed: sign === '-',
    type: 'int',
    factor, offset,
    ...range,  // never used to clamp values
    unit, mux,
    comment: null,
    values: null,
    bits: null,
    receivers,
  };
}

// The statements after the messages that say something about a signal or a message: what they say
// goes in `out`, for when all messages are known. Returns false when it cannot be read.
function parseAbout(word, text, out) {
  const read = (pattern, use) => {
    const m = pattern.exec(text);
    const ident = m && parseMessageId(m[1]);
    if (ident) use(canKey(ident.id, ident.ext), m);
    return !!ident;
  };
  switch (word) {
    case 'CM_': {
      const kind = /^\s*CM_\s+(BO_|SG_)\s/.exec(text)?.[1];
      if (!kind) return true;  // of the network, a node or an environment variable: not used
      // To the last quote: people put quotes in a comment without marking them.
      const comment = () => unescape(text.slice(text.indexOf('"') + 1, text.lastIndexOf('"')));
      return kind === 'BO_'
        ? read(/^\s*CM_\s+BO_\s+(\d+)\s*"/, (key) => out.comments.push({ key, sig: null, text: comment() }))
        : read(/^\s*CM_\s+SG_\s+(\d+)\s+([^\s"]+)\s*"/, (key, m) => out.comments.push({ key, sig: m[2], text: comment() }));
    }
    case 'VAL_': {
      if (!/^\s*VAL_\s+\d/.test(text)) return true;  // of an environment variable
      return read(/^\s*VAL_\s+(\d+)\s+([^\s"]+)/, (key, m) => {
        const values = {};
        const pair = /\s*([-+]?[\d.]+(?:[eE][-+]?\d+)?)\s+"((?:[^"\\]|\\[^])*)"/y;
        pair.lastIndex = m[0].length;
        for (let p = pair.exec(text); p; p = pair.exec(text)) values[String(Number(p[1]))] = unescape(p[2]);
        out.values.push({ key, sig: m[2], values });
      });
    }
    case 'SIG_VALTYPE_':
      return read(/^\s*SIG_VALTYPE_\s+(\d+)\s+([^\s:]+)(?:\s*:\s*|\s+)(\d)\s*;/, (key, m) => out.valTypes.push({ key, sig: m[2], vt: Number(m[3]) }));
    case 'SG_MUL_VAL_':
      return read(/^\s*SG_MUL_VAL_\s+(\d+)\s+(\S+)\s+(\S+)\s+\d/, (key, m) => out.switches.push({ key, sig: m[2], by: m[3] }));
    default:
      return true;
  }
}

// ---- the file --------------------------------------------------------------------------------------

/** Line numbers for a person: "12, 14-18 and 3 more". */
export function lineList(numbers, most = 8) {
  const runs = [];
  for (const n of numbers) {
    const last = runs.at(-1);
    if (last && last[1] === n - 1) last[1] = n;
    else runs.push([n, n]);
  }
  const shown = runs.slice(0, most).map(([a, b]) => (a === b ? `${a}` : `${a}-${b}`)).join(', ');
  const more = runs.slice(most).reduce((n, [a, b]) => n + b - a + 1, 0);
  return more ? `${shown} and ${more} more` : shown;
}

// Links every multiplexed signal to the signal that switches it (docs/profile-schema.md, `mux`): the
// one SG_MUL_VAL_ names, else the only one there is. `stated`: signal name -> name of its switch.
function linkMultiplexed(m, stated, note) {
  const switches = new Map(m.signals.filter((s) => s.mux?.role === 'multiplexor' || s.mux?.alsoMultiplexor).map((s) => [s.name, s]));
  const plain = [...switches.values()].filter((s) => s.mux.role === 'multiplexor');
  const unknown = [];
  const nested = [];
  const links = m.signals.filter((s) => s.mux && s.mux.role !== 'multiplexor').map((s) => {
    const by = stated.get(s.name);
    const only = plain.length === 1 && (switches.size === 1 || s.mux.alsoMultiplexor) ? plain[0] : null;
    return [s, by === undefined ? only : switches.get(by) || null];
  });
  for (const [s, sw] of links) {
    if (!sw || sw === s) unknown.push(s.name);
    else if (sw.mux.role !== 'multiplexor') nested.push(s.name);
    s.mux = { switch: sw && sw !== s ? sw.name : null, value: s.mux.value };
  }
  const some = (names) => names.slice(0, 5).join(', ') + (names.length > 5 ? ` and ${names.length - 5} more` : '');
  if (unknown.length) note(`Message ${m.name}: multiplexed, but the file does not say by which signal: ${some(unknown)}.`);
  if (nested.length) note(`Message ${m.name}: extended multiplexing, of which the dashboard only follows the last switch: ${some(nested)}.`);
}

/**
 * Parses DBC text.
 * @param {string} text
 * @param {{cutOff?: boolean}} [opts]  cutOff: take a file that stops halfway as it is, with a note (one
 *        that is in use already)
 * @returns {{version: string, messages: object[], warnings: string[], skipped: number[],
 *            lost: {name: string, line: number}[], loose: {msg: number, ext: boolean, signal: string}[]}}
 *   skipped: the numbers of the lines that could not be read; lost: the signals that were on them;
 *   loose: signals that may be of another message, as the line that starts theirs seems to be gone.
 * Throws an English message when nothing in it can be read, or when it stops halfway.
 */
export function parseDbc(text, { cutOff = false } = {}) {
  const lines = text.split(/\r\n?|\n/);
  let last = lines.length - 1;
  while (last > 0 && !lines[last].trim()) last--;

  const warnings = [];
  let moreNotes = 0;
  const note = (t) => { if (warnings.length < MAX_NOTES) warnings.push(t); else moreNotes++; };
  const messages = [];
  const out = { comments: [], values: [], valTypes: [], switches: [] };
  const skipped = [];
  const lost = [];
  const apart = new Map();  // message with an empty line between its signals -> how many are above it
  let version = '';
  let current = null;      // the message the signals are of
  let unread = null;       // instead of it, a line that could not be read: { line, why, signals }
  let firstProblem = null; // of a message or a signal
  let unmarked = 0;

  const stopsHalfway = (i) => {
    const what = `The file stops halfway: line ${i + 1} is not finished.`;
    if (!cutOff) throw new Error(`${what} Download or copy the file again.`);
    note(what);
  };
  const noteUnread = () => {
    if (!unread) return;
    const n = unread.signals;
    note(`Line ${unread.line} is skipped: ${unread.why}.${n ? ` So ${n === 1 ? 'is the signal' : `are the ${n} signals`} below it.` : ''}`);
    unread = null;
  };
  const skipLine = (i, why) => {
    noteUnread();
    skipped.push(i + 1);
    unread = { line: i + 1, why, signals: 0 };
  };
  const lose = (i) => {
    const name = /^\s*\S+\s+([^\s:"]+)/.exec(lines[i].slice(0, 400))?.[1];
    if (name) lost.push({ name: name.slice(0, MAX_NAME), line: i + 1 });
  };

  for (let i = 0; i <= last; i++) {
    const line = lines[i];
    const word = /^\s*([^\s:"]*)/.exec(line)[1];
    if (/^\s*(?:$|\/\/|#|;\s*$)/.test(line)) continue;

    if (word === 'BO_') {
      current = null;
      try {
        const { independent, unmarked: noMark, ...m } = parseMessage(new LineReader(line));
        noteUnread();
        current = m;
        if (!independent) messages.push(m);  // the signals of no message are read, but not kept
        if (noMark) unmarked++;
      } catch (e) {
        if (e.cut && i === last) { stopsHalfway(i); break; }
        firstProblem ??= { line: i + 1, why: e.message };
        skipLine(i, e.message);
      }
      continue;
    }

    if (word === 'SG_') {
      if (!current) {
        if (!unread) {
          firstProblem ??= { line: i + 1, why: 'signal outside a message' };
          skipLine(i, 'a signal outside a message');
        } else {
          skipped.push(i + 1);
          unread.signals++;
        }
        lose(i);
        continue;
      }
      try {
        const sig = parseSignal(new LineReader(line), i + 1, note);
        if (!sig) continue;
        const { signals: list } = current;
        list.push(sig);
        if (list.length > 1 && !lines[i - 1].trim() && !apart.has(current)) apart.set(current, list.length - 1);
      } catch (e) {
        if (e.cut && i === last) { stopsHalfway(i); break; }
        firstProblem ??= { line: i + 1, why: e.message };
        skipped.push(i + 1);
        note(`Line ${i + 1} is skipped: ${e.message}.`);
        lose(i);
      }
      continue;
    }

    const oneWord = /^\s*\S+\s*$/.test(line);
    if (oneWord && i === last && messages.length) { stopsHalfway(i); break; }
    if (!KEYWORDS.has(word)) {
      if (oneWord && !current) continue;  // such as in the list of names (NS_)
      // A signal with a mistake in its first letters, or something else, such as the start of a
      // message: then the signals below it are not of the message above it.
      const signal = /:\s*\d+\s*\|\s*\d+\s*@/.test(line);
      if (signal) {
        skipped.push(i + 1);
        note(`Line ${i + 1} is skipped: it is a signal, but does not start with SG_.`);
        lose(i);
      } else {
        current = null;
        skipLine(i, 'it is not part of a DBC file');
      }
      continue;
    }

    // Anything else ends the message.
    current = null;
    noteUnread();
    if (word === 'VERSION') {
      version = unescape(/"(.*)"/.exec(line)?.[1] ?? '');
      continue;
    }
    if (oneWord || ['NS_', 'BS_', 'BU_'].includes(word)) continue;  // one line, without an end

    // The rest ends with a ";" (a comment with "; at the end of a line), maybe lines later. One that has
    // no end stops where the next statement starts.
    const ended = (s) => (word === 'CM_' ? /"\s*;$/ : /;$/).test(s.trimEnd());
    const first = i;
    while (!ended(lines[i]) && i < last && !STATEMENT.test(lines[i + 1])) i++;
    const statement = lines.slice(first, i + 1).join('\n');
    if (!ended(lines[i])) {
      if (i === last) { stopsHalfway(first); break; }
      if (word !== 'CM_' || !/"\s*;/.test(statement)) note(`The ${word} statement at line ${first + 1} has no end.`);
    }
    if (!parseAbout(word, statement, out)) note(`Skipped unreadable ${word} statement at line ${first + 1}.`);
  }
  noteUnread();

  if (firstProblem && !messages.some((m) => m.signals.length)) {
    throw new Error(`No signal in this file can be read. The first problem is at line ${firstProblem.line}: ${firstProblem.why}. Export the file again from the program it was made with.`);
  }
  if (unmarked) {
    note(`${unmarked === 1 ? 'One message has' : `${unmarked} messages have`} a long identifier without the mark for it, and ${unmarked === 1 ? 'is' : 'are'} read as 29-bit.`);
  }

  const kept = withoutCopies(messages, note);
  const index = new Map();  // key of a message -> signal name -> signal
  for (const m of kept) {
    const key = canKey(m.id, m.ext);
    if (!index.has(key)) index.set(key, { messages: [], signals: new Map(), switches: new Map() });
    const of = index.get(key);
    of.messages.push(m);
    for (const s of m.signals) {
      if (!of.signals.has(s.name)) of.signals.set(s.name, s);
      else if (of.messages.length === 1) note(`Message ${m.name} has two signals called ${s.name}. The dashboard can only use the first.`);
    }
  }
  const signalOf = (x) => index.get(x.key)?.signals.get(x.sig);

  for (const c of out.comments) {
    if (c.sig === null) {
      const m = index.get(c.key)?.messages[0];
      if (m) m.comment = c.text;
    } else {
      const s = signalOf(c);
      if (s) {
        s.comment = c.text;
        s.bits = extractBitDescriptions(c.text);
      }
    }
  }
  for (const v of out.values) {
    const s = signalOf(v);
    if (s) s.values = v.values;
  }
  for (const v of out.valTypes) {
    const s = signalOf(v);
    if (!s) continue;
    if (v.vt === 1) s.type = 'float32';
    else if (v.vt === 2) s.type = 'float64';
  }
  for (const x of out.switches) index.get(x.key)?.switches.set(x.sig, x.by);
  for (const { messages: list, switches } of index.values()) for (const m of list) linkMultiplexed(m, switches, note);

  if (moreNotes) warnings.push(`And ${moreNotes} more notes like these.`);
  // An empty line between signals is how some write a file. As an exception, it is more likely that a line is gone.
  const loose = apart.size * 3 > kept.length ? [] : [...apart].flatMap(([m, above]) => (
    m.signals.slice(above).map((s) => ({ msg: m.id, ext: m.ext, signal: s.name }))));
  return { version, messages: kept, warnings, skipped, lost, loose };
}

// The messages, without the ones that are there twice, exactly the same. Two that differ both stay: which of
// them is on the bus nobody can tell (the automatic mapping asks).
function withoutCopies(messages, note) {
  const seen = new Map();
  return messages.filter((m) => {
    const key = canKey(m.id, m.ext);
    const what = JSON.stringify([m.dlc, m.signals]);
    const before = seen.get(key);
    if (!before) {
      seen.set(key, { name: m.name, all: new Set([what]) });
      return true;
    }
    if (before.all.has(what)) {
      note(`Message ${m.name} (${idText(m.id, m.ext)}) is in the file twice, and is used once.`);
      return false;
    }
    before.all.add(what);
    note(`Two messages have the identifier ${idText(m.id, m.ext)}: ${before.name} and ${m.name}.`);
    return true;
  });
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
 * Converts a parsed DBC to the "signals" layer of a profile (schema 1). `lost` and `loose` of parseDbc() go along
 * when there are any: the automatic mapping has to know them, also later.
 * @param {{messages: object[], lost?: object[], loose?: object[]}} dbc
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
    ...(dbc.lost?.length ? { lost: dbc.lost.slice(0, MAX_DOUBTFUL) } : {}),
    ...(dbc.loose?.length ? { loose: dbc.loose.slice(0, MAX_DOUBTFUL) } : {}),
  };
}
