// lib/twai_diag stands between the CAN driver and the chip with functions that the linker puts in the place of the driver's own.
// Without the linker's option such a function is there but nothing calls it: the firmware builds, and the repair is gone.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { test } from 'node:test';

import { root } from '../../tools/cli.mjs';

const read = (path) => readFileSync(join(root, path), 'utf8');
const names = (text, pattern) => [...text.matchAll(pattern)].map((m) => m[1]).sort();

test('every function that is wrapped has its linker option, and both boards use them', () => {
  const ini = read('platformio.ini');
  const made = names(read('lib/twai_diag/src/twai_diag.cpp'), /__wrap_(\w+)\([^;{]*\{/g);
  assert.deepEqual(made, ['twai_hal_get_events', 'twai_hal_read_rx_fifo']);
  assert.deepEqual(names(ini, /-Wl,--wrap=(\w+)/g), made);
  for (const env of ['dash', 'sim']) assert.match(ini.split(`[env:${env}]`)[1].split('\n[env:')[0], /\$\{\w+\.build_flags_twai\}/, env);
});

test('on the ESP32-S3 the receive buffer begins again after it ran over', () => {
  const body = read('lib/twai_diag/src/twai_diag.cpp').split('__wrap_twai_hal_read_rx_fifo(')[1];
  assert.match(body, /#if CONFIG_IDF_TARGET_ESP32S3\s*if \(twai_diag::buffer == Buffer::BeginAgain && [\s\S]*mode_reg\.rm = 1;\s*TWAI\.mode_reg\.rm = 0;[\s\S]*#endif/);
});
