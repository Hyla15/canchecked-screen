// The bench simulator's ECU table (src/sim/generated/sim_ecus.h) and its generator.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { ECUS, OUT, cycleTimes, ecuTable, isCounter, renderSimEcus, root } from '../../tools/make_sim_ecus.mjs';
import { decodeDbcBytes, parseDbc, toSignalsLayer } from '../../web/js/dbc/parser.js';
import { autoMap } from '../../web/js/profile/automap.js';
import { CHANNEL_IDS } from '../../web/js/profile/channels.js';

test('the committed table is up to date', () => {
  const committed = readFileSync(join(root, OUT), 'utf8');
  assert.equal(committed, renderSimEcus(), `${OUT} is out of date; run node tools/make_sim_ecus.mjs`);
});

test('every ECU carries the channels the automatic mapping finds, once each', () => {
  for (const def of ECUS) {
    const t = ecuTable(def);
    const layer = toSignalsLayer(parseDbc(decodeDbcBytes(readFileSync(join(root, def.dbc)))));
    const map = autoMap(layer).channels;
    const carried = t.messages.flatMap((m) => m.signals.filter((s) => s.kind === 'Channel').map((s) => [s.channel, m.id, s.name]));
    assert.deepEqual(carried.map(([ch]) => ch).sort(), Object.keys(map).sort(), def.id);
    for (const [ch, id, name] of carried) {
      assert.ok(CHANNEL_IDS.includes(ch), ch);
      assert.equal(map[ch].msg, id, `${def.id} ${ch}`);
      assert.equal(map[ch].signal, name, `${def.id} ${ch}`);
    }
  }
});

test('message rates: GenMsgCycleTime, else 50 Hz and 0x340 at 10 Hz', () => {
  const me442 = ecuTable(ECUS.find((e) => e.id === 'me442'));
  for (const m of me442.messages) assert.equal(m.periodMs, m.id === 0x340 ? 100 : 20, m.name);

  const haltech = ecuTable(ECUS.find((e) => e.id === 'haltech'));
  assert.equal(haltech.messages.length, 62);
  const text = readFileSync(join(root, 'test/fixtures/Haltech_Broadcast_V2.dbc'), 'latin1');
  const cycles = cycleTimes(text);
  assert.equal(cycles.size, 62);
  for (const m of haltech.messages) assert.equal(m.periodMs, cycles.get(String(m.id)), m.name);
  assert.equal(haltech.messages.find((m) => m.id === 0x360).periodMs, 20);
});

test('cycle times of extended messages and a zero cycle time', () => {
  const text = 'BA_ "GenMsgCycleTime" BO_ 2566844672 100;\nBA_ "GenMsgCycleTime" BO_ 512 0;\nBA_ "GenMsgCycleTime" BO_ 513 50;\n';
  const c = cycleTimes(text);
  assert.equal(c.get('x' + (2566844672 - 0x80000000)), 100);
  assert.equal(c.has('512'), false, 'a cycle time of 0 means none');
  assert.equal(c.get('513'), 50);
});

test('counters, bit masks and unit conversions', () => {
  assert.ok(isCounter('Trigger_Counter'));
  assert.ok(isCounter('AliveCounter'));
  assert.ok(isCounter('msg_alive'));
  assert.ok(isCounter('Error_Count'));
  assert.ok(!isCounter('Knock_Evs_Cnt'));
  assert.ok(!isCounter('Account'));
  assert.ok(!isCounter('Countdown'));

  const me442 = ecuTable(ECUS.find((e) => e.id === 'me442'));
  const eps = me442.messages.flatMap((m) => m.signals).find((s) => s.name === 'EPS_Ev_Msk');
  assert.equal(eps.channel, 'protection_flags');
  assert.equal(eps.flags, 0x7Fn);

  const emu = ecuTable(ECUS.find((e) => e.id === 'emu'));
  const oilp = emu.messages.flatMap((m) => m.signals).find((s) => s.name === 'OIL_PRESSURE');
  assert.equal(oilp.channel, 'oil_press');
  assert.equal(oilp.scale, 100, 'bar to kPa');
});
