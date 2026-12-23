import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import {
  parseDbc, decodeDbcBytes, extractBitDescriptions, lineList, toSignalsLayer,
} from '../../web/js/dbc/parser.js';

const fixture = (name) => fileURLToPath(new URL(`../fixtures/${name}`, import.meta.url));
const me14 = () => parseDbc(decodeDbcBytes(readFileSync(fixture('ME1_4.dbc'))));
const msg = (dbc, id, ext = false) => dbc.messages.find((m) => m.id === id && m.ext === ext);
const sig = (m, name) => m.signals.find((s) => s.name === name);

test('ME1_4: all messages are found, nothing is lost', () => {
  const dbc = me14();
  assert.deepEqual(dbc.warnings, []);
  assert.deepEqual(
    dbc.messages.map((m) => m.id).sort((a, b) => a - b),
    [768, 769, 770, 771, 772, 773, 774, 775, 832],
  );
  const counts = Object.fromEntries(dbc.messages.map((m) => [m.name, m.signals.length]));
  assert.deepEqual(counts, {
    ME1_8: 4, ME1_7: 5, ME1_In_1: 1, ME1_6: 4, ME1_4: 5, ME1_5: 4, ME1_3: 4, ME1_2: 6, ME1_1: 4,
  });
  for (const m of dbc.messages) {
    assert.equal(m.ext, false);
    assert.equal(m.dlc, 8);
    assert.equal(m.tx, '');
  }
});

test('ME1_4: signal fields', () => {
  const dbc = me14();
  const rpm = sig(msg(dbc, 768), 'RPM');
  assert.deepEqual(
    { start: rpm.start, len: rpm.len, order: rpm.order, signed: rpm.signed, factor: rpm.factor, offset: rpm.offset },
    { start: 0, len: 16, order: 'intel', signed: false, factor: 1, offset: 0 },
  );
  const clt = sig(msg(dbc, 772), 'CLT');
  assert.equal(clt.signed, true);
  assert.equal(clt.factor, 0.1);
  assert.equal(clt.unit, 'deg C');
  const afr = sig(msg(dbc, 769), 'AFR_Target');
  assert.equal(afr.offset, 7.5);
  assert.equal(afr.min, 7.5);
  assert.equal(afr.max, 20.25);
  const oilT = sig(msg(dbc, 772), 'Oil_T');
  assert.equal(oilT.min, -3276.8);
  assert.equal(oilT.max, 3276.7);
});

test('ME1_4: [0|0] means "no range" and is never used to clamp', () => {
  const dbc = me14();
  const map = sig(msg(dbc, 768), 'MAP');
  assert.equal(map.min, null);
  assert.equal(map.max, null);
  // [0|255] is a real range.
  const knock = sig(msg(dbc, 774), 'Knock_Evs_Cnt');
  assert.equal(knock.min, 0);
  assert.equal(knock.max, 255);
});

test('ME1_4: same signal name in two messages stays separate', () => {
  const dbc = me14();
  const a = sig(msg(dbc, 773), 'Vehicle_Speed');
  const b = sig(msg(dbc, 832), 'Vehicle_Speed');
  assert.equal(a.start, 24);
  assert.equal(b.start, 0);
});

test('ME1_4: multi-line comment and bit descriptions', () => {
  const dbc = me14();
  const eps = sig(msg(dbc, 773), 'EPS_Ev_Msk');
  assert.match(eps.comment, /^Bitmask\./);
  assert.ok(eps.comment.includes('\n6 - Overboost'));
  assert.deepEqual(eps.bits, {
    0: 'Oil Temperature', 1: 'Oil Pressure', 2: 'Fuel Pressure', 3: 'Lambda',
    4: 'EGT', 5: 'Knock', 6: 'Overboost',
  });
  // Other signals have no comment.
  assert.equal(sig(msg(dbc, 768), 'RPM').comment, null);
});

test('ME1_4: signals layer is plain JSON with the schema fields', () => {
  const layer = toSignalsLayer(me14());
  assert.equal(layer.schema, 1);
  const json = JSON.parse(JSON.stringify(layer));
  assert.deepEqual(json, layer);
  const s = layer.messages[0].signals[0];
  assert.deepEqual(Object.keys(s), [
    'name', 'start', 'len', 'order', 'signed', 'type', 'factor', 'offset', 'min', 'max', 'unit',
    'mux', 'comment', 'values', 'bits',
  ]);
  assert.equal('receivers' in s, false);
});

test('Windows-1252 bytes are decoded (degree sign as 0xB0)', () => {
  const bytes = new Uint8Array([...Buffer.from('BO_ 1 A: 8 X\n SG_ T : 0|8@1+ (1,0) [0|0] "'), 0xb0, ...Buffer.from('C" X\n')]);
  const dbc = parseDbc(decodeDbcBytes(bytes));
  assert.equal(dbc.messages[0].signals[0].unit, '°C');
});

test('extended IDs, Motorola, multiplexing, value tables, float types', () => {
  const text = [
    'VERSION "1.2"',
    '',
    'NS_ :',
    '\tCM_',
    '\tSIG_VALTYPE_',
    '',
    'BS_:',
    'BU_: ECU DASH',
    '',
    'BO_ 2566844926 Ext_Msg: 8 ECU',
    ' SG_ Mode M : 0|8@1+ (1,0) [0|0] "" DASH',
    ' SG_ A m0 : 8|16@1- (0.5,-10) [0|0] "bar" DASH',
    ' SG_ B m1 : 15|12@0+ (1,0) [0|4095] "" DASH',
    '',
    'BO_ 100 Floats: 8 ECU',
    ' SG_ F32 : 0|32@1- (1,0) [0|0] "" DASH',
    ' SG_ Gear : 32|4@1+ (1,0) [0|15] "" DASH',
    '',
    'BO_ 3221225472 VECTOR__INDEPENDENT_SIG_MSG: 0 Vector__XXX',
    ' SG_ Orphan : 0|8@1+ (1,0) [0|0] "" Vector__XXX',
    '',
    'CM_ BO_ 100 "Float test";',
    'CM_ "network comment";',
    'BA_DEF_ BO_ "GenMsgCycleTime" INT 0 65535;',
    'BA_ "GenMsgCycleTime" BO_ 100 20;',
    'VAL_ 100 Gear 0 "N" 1 "1st" 2 "2nd" ;',
    'VAL_TABLE_ Gears 0 "N" 1 "1st";',
    'SIG_VALTYPE_ 100 F32 : 1;',
    '',
  ].join('\r\n');
  const dbc = parseDbc(text);
  assert.equal(dbc.version, '1.2');
  assert.deepEqual(dbc.warnings, []);
  assert.equal(dbc.messages.length, 2, 'independent pseudo-message is dropped');

  const ext = msg(dbc, 0x18fef1fe, true);
  assert.ok(ext, 'extended message');
  assert.equal(ext.tx, 'ECU');
  assert.deepEqual(sig(ext, 'Mode').mux, { role: 'multiplexor' });
  assert.deepEqual(sig(ext, 'A').mux, { switch: 'Mode', value: 0 });
  assert.equal(sig(ext, 'A').offset, -10);
  const b = sig(ext, 'B');
  assert.equal(b.order, 'motorola');
  assert.deepEqual(b.mux, { switch: 'Mode', value: 1 });
  assert.deepEqual(b.receivers, ['DASH']);

  const f = msg(dbc, 100);
  assert.equal(f.comment, 'Float test');
  assert.equal(sig(f, 'F32').type, 'float32');
  assert.equal(sig(f, 'Gear').type, 'int');
  assert.deepEqual(sig(f, 'Gear').values, { 0: 'N', 1: '1st', 2: '2nd' });
});

test('broken non-signal statements become warnings, broken signals are errors', () => {
  const ok = parseDbc('BO_ 1 A: 8 X\n SG_ S : 0|8@1+ (1,0) [0|0] "" X\nVAL_ 1 S 0 "x" garbage garbage;\nCM_ SG_ 1 S "hi";\n');
  assert.equal(ok.messages[0].signals[0].comment, 'hi');
  // "garbage" after the values ends the value list; the rest of the statement is skipped.
  assert.deepEqual(ok.messages[0].signals[0].values, { 0: 'x' });

  const bad = parseDbc('BO_ 1 A: 8 X\nSIG_VALTYPE_ 1 ;\nCM_ SG_ 1 S "after";\n');
  assert.equal(bad.warnings.length, 1);
  assert.match(bad.warnings[0], /SIG_VALTYPE_/);

  assert.throws(() => parseDbc('BO_ 1 A: 8 X\n SG_ S : 0|8@2+ (1,0) [0|0] "" X\n'), /byte order/);
  assert.throws(() => parseDbc('BO_ 1 A: 8 X\n SG_ S : 0|0@1+ (1,0) [0|0] "" X\n'), /length/);
  assert.throws(() => parseDbc(' SG_ S : 0|8@1+ (1,0) [0|0] "" X\n'), /outside a message/);
});

test('a signal outside 8 bytes (CAN FD) is left out with a warning, the rest is read', () => {
  const dbc = parseDbc('BO_ 1 Fd: 64 X\n SG_ Near : 0|8@1+ (1,0) [0|0] "" X\n SG_ Far : 256|16@1+ (1,0) [0|0] "" X\n'
    + ' SG_ Long : 0|128@1+ (1,0) [0|0] "" X\nBO_ 2 B: 8 X\n SG_ S : 56|8@1+ (1,0) [0|0] "" X\nCM_ SG_ 1 Far "gone";\n');
  assert.deepEqual(dbc.messages.map((m) => m.signals.map((s) => s.name)), [['Near'], ['S']]);
  assert.deepEqual(dbc.warnings, [
    'Signal Far at line 3 is left out: it does not fit in 8 bytes (start bit 256, 16 bits). The dashboard does not receive CAN FD.',
    'Signal Long at line 4 is left out: it does not fit in 8 bytes (start bit 0, 128 bits). The dashboard does not receive CAN FD.',
  ]);
});

test('escaped quotes in strings', () => {
  const dbc = parseDbc('BO_ 1 A: 8 X\n SG_ S : 0|8@1+ (1,0) [0|0] "" X\nCM_ SG_ 1 S "say \\"hi\\"";\n');
  assert.equal(dbc.messages[0].signals[0].comment, 'say "hi"');
});

test('extractBitDescriptions', () => {
  assert.equal(extractBitDescriptions(null), null);
  assert.equal(extractBitDescriptions('just text'), null);
  assert.equal(extractBitDescriptions('0 - only one'), null);
  assert.deepEqual(extractBitDescriptions('bit 3: Lambda\nBit 12 = Knock'), { 3: 'Lambda', 12: 'Knock' });
  assert.deepEqual(extractBitDescriptions('  0 -  a - b  \r\n1:c\n2 -  \n64 - no bit'), { 0: 'a - b', 1: 'c' });
});

test('a comment made to keep the browser busy does not', () => {
  const started = performance.now();
  for (const line of [`1 -${' '.repeat(50000)}\u2028`, `1 - x${' '.repeat(50000)}\u2028`, `${' '.repeat(50000)}1${' '.repeat(50000)}`, `bit${' '.repeat(50000)}`]) {
    extractBitDescriptions(`${line}\n${line}`);
  }
  assert.ok(performance.now() - started < 500, `${Math.round(performance.now() - started)} ms`);
});

test('parts that are read over: names, comments of the network and of nodes, environment variables', () => {
  const dbc = parseDbc('VERSION "1"\nNS_ :\n\tCM_\n\tBA_\nBS_:\nBU_: X\nBO_ 1 A: 8 X\n SG_ S : 0|8@1+ (1,0) [0|0] "" X\n'
    + 'CM_ "the network";\nCM_ BU_ X "a node";\nVAL_ Env 0 "off";\nSIG_VALTYPE_ 1 Gone : 1;\nSG_MUL_VAL_ 1 S S 0-0;\n');
  assert.equal(dbc.version, '1');
  assert.equal(dbc.messages[0].signals[0].comment, null);
  assert.equal(dbc.messages[0].signals[0].type, 'int');
  assert.deepEqual(dbc.warnings, []);
  assert.throws(() => parseDbc('BO_ 1 A: 8 X\n SG_ S : 0|8@1* (1,0) [0|0] "" X\n'), /invalid sign/);
});

test('the last statement of a file may be the list of names', () => {
  assert.deepEqual(parseDbc('NS_ :\n\tCM_\n').messages, []);
});

// ---- files as people have them -----------------------------------------------------------------------

const HEAD = 'VERSION ""\nNS_ :\n\tCM_\nBS_:\nBU_: X\n';
const RPM = ' SG_ RPM : 0|16@1+ (1,0) [0|0] "rpm" X\n';
const CLT = ' SG_ CLT : 16|16@1- (0.1,0) [0|0] "°C" X\n';
const names = (dbc) => dbc.messages.map((m) => [m.name, ...m.signals.map((s) => s.name)]);

test('the same file with other line ends, indented, and in UTF-16', () => {
  const text = `${HEAD}BO_ 1 A: 8 X\n${RPM}${CLT}\nCM_ SG_ 1 RPM "two\nlines";\nSIG_VALTYPE_ 1 RPM : 1;\n`;
  const plain = parseDbc(text);
  assert.equal(plain.messages[0].signals[0].comment, 'two\nlines');
  for (const other of [text.replaceAll('\n', '\r\n'), text.replaceAll('\n', '\r')]) assert.deepEqual(parseDbc(other), plain);
  assert.deepEqual(names(parseDbc(text.replaceAll('\n', '\n   '))), names(plain));
  const le = Buffer.from(text, 'utf16le');
  const be = Buffer.from(le).swap16();
  const bom = (a, b, rest) => new Uint8Array([a, b, ...rest]);
  for (const [what, bytes] of Object.entries({ le, be, 'le, marked': bom(0xff, 0xfe, le), 'be, marked': bom(0xfe, 0xff, be) })) {
    assert.deepEqual(parseDbc(decodeDbcBytes(new Uint8Array(bytes))), plain, what);
  }
});

test('one damaged line costs that line, and the user hears which', () => {
  const dbc = parseDbc(`${HEAD}BO_ 1 A: 8 X\n${RPM} SG_ Bad : 0|16@1+ (0,1,0) [0|0] "" X\n${CLT}`);
  assert.deepEqual(names(dbc), [['A', 'RPM', 'CLT']]);
  assert.deepEqual(dbc.skipped, [8]);
  assert.deepEqual(dbc.lost, [{ name: 'Bad', line: 8 }]);
  assert.deepEqual(toSignalsLayer(dbc).lost, dbc.lost);
  assert.deepEqual(Object.keys(toSignalsLayer(me14())), ['schema', 'messages'], 'only when there are any');
  assert.deepEqual(dbc.warnings, ['Line 8 is skipped: a comma in the factor or the offset (0.1 has a point).']);

  for (const [line, why] of [
    [' SG_ Bad : 0|16@1+ (NaN,0) [0|0] "" X', /expected the factor/], [' SG_ Bad : 0|16@1+ (1e999,0) [0|0] "" X', /not endless/],
    [' SG_ Bad : 0|0@1+ (1,0) [0|0] "" X', /invalid length 0/], [' SG_ Bad : 1.5|8@1+ (1,0) [0|0] "" X', /invalid start bit 1\.5/],
    [' SG_ Bad name : 0|8@1+ (1,0) [0|0] "" X', /'name' after the name Bad means nothing/], [' SG_ Bad : 0|8@1+ (1,0) [0|0] "V X', /no quote at its end/],
    [` SG_ ${'x'.repeat(129)} : 0|8@1+ (1,0) [0|0] "" X`, /name is too long/], [' SG_ Bad : 0|8@1+ (1,0) 0|0] "" X', /expected '\['/],
    [' SG_ Bad : 0|8', /expected '@'/], ['XG_ Bad : 0|8@1+ (1,0) [0|0] "" X', /does not start with SG_/],
  ]) {
    const d = parseDbc(`${HEAD}BO_ 1 A: 8 X\n${RPM}${line}\n${CLT}`);
    assert.deepEqual(names(d), [['A', 'RPM', 'CLT']], line);
    assert.deepEqual([d.skipped, d.warnings.length], [[8], 1], line);
    assert.match(d.warnings[0], why);
  }
});

test('a damaged line that starts a message costs its signals too: nobody knows whose they are', () => {
  for (const [line, why] of [
    ['BO_ 2 B 8 X', /expected ':'/], ['BO_ two B: 8 X', /two is not a CAN identifier/], ['BO_ 99999999999 B: 8 X', /not a CAN identifier/],
    ['BO_ 1610612736 B: 8 X', /not a CAN identifier/], ['BO_ 2 B: 99999 X', /99999 bytes does not exist/], ['O_ 2 B: 8 X', /not part of a DBC/],
    [`BO_ 2 ${'x'.repeat(129)}: 8 X`, /name is too long/],
  ]) {
    const dbc = parseDbc(`${HEAD}BO_ 1 A: 8 X\n${RPM}\n${line}\n${CLT}${CLT}\nBO_ 3 C: 8 X\n${CLT}`);
    assert.deepEqual(names(dbc), [['A', 'RPM'], ['C', 'CLT']], line);
    assert.deepEqual(dbc.skipped, [9, 10, 11]);
    assert.equal(dbc.lost.length, 2);
    assert.match(dbc.warnings[0], why);
    assert.match(dbc.warnings[0], /^Line 9 is skipped: .*So are the 2 signals below it\.$/);
  }
  // And one without its message at all.
  const loose = parseDbc(`${HEAD}${CLT}BO_ 1 A: 8 X\n${RPM}`);
  assert.deepEqual([names(loose), loose.skipped], [[['A', 'RPM']], [6]]);
});

test('signals after an empty line may be of a message that is gone', () => {
  const file = (...messages) => parseDbc(`${HEAD}${messages.join('\n')}`);
  const one = (id) => `BO_ ${id} M${id}: 8 X\n${RPM}`;
  const dbc = file(one(1), CLT, one(2), one(3));
  assert.deepEqual(dbc.loose, [{ msg: 1, ext: false, signal: 'CLT' }]);
  assert.deepEqual(names(dbc)[0], ['M1', 'RPM', 'CLT'], 'it is kept');
  assert.deepEqual(toSignalsLayer(dbc).loose, dbc.loose);
  assert.deepEqual(file(one(1), CLT, one(2), CLT, one(3)).loose, [], 'this file is written like that');
});

test('a file that stops halfway is refused, unless it is in use already', () => {
  const whole = `${HEAD}BO_ 1 A: 8 X\n${RPM}${CLT}CM_ SG_ 1 RPM "speed";\nVAL_ 1 RPM 0 "off" ;\n`;
  const at = (what, more = 0) => whole.slice(0, whole.indexOf(what) + what.length + more);
  for (const cut of [at('SG_ CLT'), at('SG_ CLT : 16|16'), at('"°C'), at('RPM "sp'), at('CM_ SG_ 1'), at('0 "off"'), at(CLT, 1), at(CLT, 2), at('A: 8 X', -6)]) {
    assert.throws(() => parseDbc(cut), /^Error: The file stops halfway: line \d+ is not finished\. Download or copy the file again\.$/, cut.slice(-20));
    const kept = parseDbc(cut, { cutOff: true });
    assert.match(kept.warnings.at(-1), /stops halfway/);
  }
  assert.deepEqual(names(parseDbc(at('"°C'), { cutOff: true })), [['A', 'RPM']]);
  for (const fine of [whole, whole.trimEnd(), at(CLT), at('"°C"')]) assert.deepEqual(parseDbc(fine).warnings, []);
});

test('quotes in a comment, and one without an end, do not swallow what follows', () => {
  const after = 'SIG_VALTYPE_ 1 RPM : 1;\n';
  const comment = (c) => {
    const dbc = parseDbc(`BO_ 1 A: 8 X\n SG_ RPM : 0|32@1- (1,0) [0|0] "" X\n${c}\n${after}`);
    assert.equal(dbc.messages[0].signals[0].type, 'float32', c);
    return [dbc.messages[0].signals[0].comment, dbc.warnings];
  };
  assert.deepEqual(comment('CM_ SG_ 1 RPM "a 5" pipe";'), ['a 5" pipe', []]);
  assert.deepEqual(comment('CM_ SG_ 1 RPM "a\nBO_ in a comment; is text\n" ;'), ['a\nBO_ in a comment; is text\n', []]);
  assert.deepEqual(comment('CM_ SG_ 1 RPM "good"; // remark'), ['good', []]);
  assert.deepEqual(comment('CM_ SG_ 1 RPM "no end;')[1], ['The CM_ statement at line 3 has no end.']);
});

test('multiplexing: the switch that is stated, the only one, or none', () => {
  const file = (...rest) => parseDbc(['BO_ 1 A: 8 X', ' SG_ Inner m0M : 8|8@1+ (1,0) [0|0] "" X', ' SG_ Page M : 0|8@1+ (1,0) [0|0] "" X',
    ' SG_ B m1 : 16|8@1+ (1,0) [0|0] "" X', ' SG_ C m3 : 16|8@1+ (1,0) [0|0] "" X', ...rest, ''].join('\n'));
  const mux = (dbc) => Object.fromEntries(dbc.messages[0].signals.map((s) => [s.name, s.mux]));
  const stated = file('SG_MUL_VAL_ 1 Inner Page 0-0;', 'SG_MUL_VAL_ 1 B Page 1-1;', 'SG_MUL_VAL_ 1 C Inner 3-3, 5-5;');
  assert.deepEqual(mux(stated), {
    Inner: { switch: 'Page', value: 0 }, Page: { role: 'multiplexor' }, B: { switch: 'Page', value: 1 }, C: { switch: 'Inner', value: 3 },
  });
  assert.deepEqual(stated.warnings, ['Message A: extended multiplexing, of which the dashboard only follows the last switch: C.']);
  const silent = file();
  assert.deepEqual(mux(silent).Inner, { switch: 'Page', value: 0 });
  assert.deepEqual(mux(silent).B, { switch: null, value: 1 });
  assert.deepEqual(silent.warnings, ['Message A: multiplexed, but the file does not say by which signal: B, C.']);
});

test('messages and names that are there twice, and identifiers without their mark', () => {
  const dbc = parseDbc(`BO_ 1 A: 8 X\n${RPM}BO_ 1 A: 8 X\n${RPM}BO_ 1 B: 8 X\n${CLT}${CLT}BO_ 217056256 C: 8 X\n${RPM}CM_ SG_ 217056256 RPM "hi";\n`);
  assert.deepEqual(names(dbc), [['A', 'RPM'], ['B', 'CLT', 'CLT'], ['C', 'RPM']]);
  assert.deepEqual([dbc.messages[2].ext, dbc.messages[2].signals[0].comment], [true, 'hi']);
  assert.deepEqual(dbc.warnings, [
    'One message has a long identifier without the mark for it, and is read as 29-bit.',
    'Message A (0x001) is in the file twice, and is used once.',
    'Two messages have the identifier 0x001: A and B.',
  ]);
  assert.match(parseDbc(`BO_ 1 B: 8 X\n${CLT}${CLT}`).warnings[0], /two signals called CLT/);
});

test('a file made to keep the browser busy does not', () => {
  const started = performance.now();
  const n = 60000;
  const many = parseDbc(`BO_ 1 A: 8 X\n${' SG_ x\n'.repeat(n)}${RPM}`);
  assert.equal(many.skipped.length, n);
  assert.equal(many.warnings.length, 41);
  assert.equal(many.warnings.at(-1), `And ${n - 40} more notes like these.`);
  for (const text of [
    ' '.repeat(1e6), `CM_ ${'" '.repeat(5e5)}`, `BO_ 1 A: 8 X\n SG_ ${'m'.repeat(1e6)}`, `BO_ 1 A: 8 X\n SG_ a${' '.repeat(1e6)}m1${' '.repeat(1e6)}`,
    `BO_ 1 A: 8 X\n${RPM}VAL_ 1 RPM ${'1 "a" '.repeat(2e5)}`, `BO_ 1 A: 8 X\n${RPM}CM_ SG_ 1 RPM "${'\n'.repeat(1e6)}`, `VERSION "${'"'.repeat(1e6)}`,
    `BO_ 1 A: 8 X\n SG_ B : ${'1'.repeat(1e6)}`, '\n'.repeat(4e6), `BO_ 1 A: 8 X\n${RPM.repeat(3e4)}`, `BO_ 1 A: 8 X\n${RPM}`.repeat(3e4),
  ]) {
    try { parseDbc(text, { cutOff: true }); } catch { /* refused is fine */ }
  }
  assert.ok(performance.now() - started < 8000, `${Math.round(performance.now() - started)} ms`);
});

test('line numbers for a person', () => {
  assert.equal(lineList([12]), '12');
  assert.equal(lineList([1, 2, 3, 7]), '1-3, 7');
  assert.equal(lineList([1, 3, 5, 6, 7], 2), '1, 3 and 3 more');
});
