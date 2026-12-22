// The Content-Security-Policy of the page (dash::pagePolicy) and what it asks of the page's code. No
// browser here: that nothing is blocked shows in the console of a real one, on every tab.

import assert from 'node:assert/strict';
import { readdirSync, readFileSync } from 'node:fs';
import { join } from 'node:path';
import { after, before, test } from 'node:test';

import { root } from '../../tools/cli.mjs';
import { startDashboard } from './mock_dashboard.mjs';

let dash;
before(async () => { dash = await startDashboard(); });
after(() => dash.stop());

test('the policy of the mock server is the one of the firmware (test/test_request_guard)', async () => {
  for (const path of ['/', '/js/app.js', '/css/app.css']) {
    const res = await dash.real(dash.base + path);
    assert.equal(res.headers.get('content-security-policy'),
      `default-src 'none'; script-src 'self'; style-src 'self'; img-src data:; connect-src 'self' ws://${new URL(dash.base).host}; `
      + "base-uri 'none'; form-action 'none'; frame-ancestors 'none'");
    await res.arrayBuffer();
  }
});

test('the page has no code or style that the policy blocks', () => {
  const web = join(root, 'web');
  const files = readdirSync(web, { recursive: true }).map(String).filter((f) => /\.(js|html|css)$/.test(f));
  assert.ok(files.length > 30, 'the files of the page were found');
  const blocked = [
    /setAttribute\(\s*['"]style['"]/, /\.innerHTML|\.outerHTML|insertAdjacentHTML|document\.write/,
    /\beval\(|new Function\(|setTimeout\(\s*['"`]/, /\bnew (Shared)?Worker\(|importScripts\(/, /@import|@font-face/,
  ];
  for (const file of files) {
    const text = readFileSync(join(web, file), 'utf8');
    for (const what of blocked) assert.doesNotMatch(text, what, file);
    if (!file.endsWith('.html')) continue;
    assert.doesNotMatch(text, /<style|\sstyle=|\son[a-z]+=|javascript:/i, file);
    for (const [, attributes, code] of text.matchAll(/<script([^>]*)>([\s\S]*?)<\/script>/g)) {
      assert.match(attributes, /\ssrc="\/js\//, `${file}: a script of its own`);
      assert.equal(code.trim(), '');
    }
  }
});
