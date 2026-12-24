// A home network can come from more than one box: a repeater, or a mesh. Without these settings Arduino joins the first one it
// hears. On the bench that was one at -92 dBm while the router was there at -46: small messages arrived, pages and uploads
// did not (docs/hardening.md, finding 55). There is no radio in the tests, so this looks at the source.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { root } from '../../tools/cli.mjs';

test('the strongest box of the home network is joined, not the first one heard', () => {
  const source = readFileSync(join(root, 'src/net/wifi_manager.cpp'), 'utf8');
  const all = source.indexOf('WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);');
  const strongest = source.indexOf('WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);');
  const starts = source.indexOf('apply(cfg, now, true);');
  assert.ok(all > 0 && strongest > 0 && starts > 0);
  assert.ok(all < starts && strongest < starts, 'before the first try');
});
