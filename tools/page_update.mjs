// What the web page does when the dashboard gets other software while it is open, or cannot be reached, in a real
// Chromium against the mock server:
//
//   node tools/page_update.mjs
//
// It plays each case with a copy of web/, in which it changes a file, and says for each whether it went as it should. Never
// may a page run files of two versions: every file that a page asks for has the fingerprint of its own in the address.
// Which browser: see tools/chromium.mjs. Not a part of `npm test`: that has no browser.

import assert from 'node:assert/strict';
import { appendFileSync, cpSync, mkdtempSync, readFileSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';

import { Browser, startMock } from './chromium.mjs';
import { root } from './cli.mjs';

const VIEW = "document.getElementById('view').textContent";
const BANNER = "!document.getElementById('newpage').hidden";
const NEW_SOFTWARE = 'The dashboard has new software. Reload the page to open the';

const web = join(mkdtempSync(join(tmpdir(), 'dash-web-')), 'web');
cpSync(join(root, 'web'), web, { recursive: true });
const mock = await startMock([`--web=${web}`]);
const browser = new Browser();
let updates = 0;

// Other software on the dashboard: one more line in a file that every tab uses. The connection drops, as in a restart.
async function update() {
  appendFileSync(join(web, 'js/ui.js'), `\nexport const update${++updates} = true;\n`);
  await fetch(`${mock.url}__restarted`, { method: 'POST' });
}

const build = async () => (await (await fetch(`${mock.url}api/info`)).json()).firmware.web;

// The page, with tab `id` open. `without`: files that do not come (as a pattern), until allow().
async function open(id, { without = [] } = {}) {
  const tab = await browser.tab();
  await tab.send('Network.setBlockedURLs', { urls: without });
  await tab.send('Page.navigate', { url: `${mock.url}#/${id}` });
  await tab.until(`${VIEW}.length > 100`, `the ${id} tab`);
  await tab.until("document.getElementById('conn-pill').textContent === 'Connected'", 'the connection');
  return tab;
}

const allow = (tab) => tab.send('Network.setBlockedURLs', { urls: [] });
const go = (tab, id) => tab.run(`location.hash = '#/${id}'`);
const shows = (tab, text) => tab.until(`${VIEW}.includes(${JSON.stringify(text)})`, `"${text}"`, 15000)
  .catch(async (e) => { throw new Error(`${e.message} There is: ${(await tab.run(VIEW)).slice(0, 200)}`); });
const press = (tab, text) => tab.run(`[...document.querySelectorAll('button')].find((b) => b.offsetParent && b.textContent === ${JSON.stringify(text)}).click()`);

// The versions of the files that the tab has asked for since forget().
const versions = (tab) => new Set(tab.asked.map((url) => /\/v\/(\w+)\//.exec(url)?.[1]).filter(Boolean));

const CASES = {
  'every tab was loaded: they all still open, with their own files, and the banner is there': async () => {
    const own = await build();
    const tab = await open('live');
    await tab.quiet();
    await update();
    await tab.until(BANNER, 'the banner');
    for (const [id, text] of [['display', 'Pages'], ['logs', 'Logs'], ['profiles', 'Add a profile'], ['can', 'CAN sniffer'], ['network', 'Home network'], ['update', 'Updates from the internet']]) {
      await go(tab, id);
      await shows(tab, text);
    }
    assert.deepEqual([...versions(tab)], [own]);
    return tab;
  },

  'a tab that was not loaded: it says so, and after Reload it opens with the new files only': async () => {
    const own = await build();
    const tab = await open('live', { without: ['*/js/pages/display.js'] });
    await tab.quiet();
    await update();
    await allow(tab);
    await go(tab, 'display');
    await shows(tab, `${NEW_SOFTWARE} Display tab.`);
    assert.equal(await tab.run(BANNER), true);
    assert.deepEqual([...versions(tab)], [own], 'nothing of the new version is asked for');
    assert.deepEqual([...tab.requests.values()].filter((r) => r.url.endsWith('/display.js')).map((r) => r.status).filter(Boolean), [404]);
    tab.forget();
    await press(tab, 'Reload');
    await shows(tab, 'Pixel shift');
    assert.equal(await tab.run(BANNER), false);
    await tab.quiet();
    assert.deepEqual([...versions(tab)], [await build()], 'and nothing of the old one after');
    return tab;
  },

  'changes on Display that were not saved are there again after that': async () => {
    const tab = await open('display', { without: ['*/js/pages/logs.js'] });
    const box = "[...document.querySelectorAll('label')].find((l) => l.textContent.startsWith('Pixel shift')).querySelector('input')";
    const was = await tab.run(`${box}.checked`);
    await tab.run(`${box}.click()`);
    await update();
    await allow(tab);
    await tab.until(BANNER, 'the banner');
    await go(tab, 'logs');
    await shows(tab, `${NEW_SOFTWARE} Logs tab.`);
    await press(tab, 'Reload');
    await shows(tab, 'Log');
    await tab.until(`!(${BANNER})`, 'the new page');
    await go(tab, 'display');
    await shows(tab, 'Pixel shift');
    assert.equal(await tab.run(`${box}.checked`), !was);
    return tab;
  },

  'out of reach: what was loaded opens, what was not says so, and comes with Try again': async () => {
    const tab = await open('live', { without: ['*/js/pages/network.js'] });
    await tab.quiet();
    await tab.send('Network.emulateNetworkConditions', { offline: true, latency: 0, downloadThroughput: -1, uploadThroughput: -1 });
    await go(tab, 'logs');
    await shows(tab, 'The dashboard is not reachable.');
    assert.ok(!(await tab.run(VIEW)).includes('was not loaded yet'));
    await go(tab, 'network');
    await shows(tab, 'The Network tab was not loaded yet. The dashboard is not reachable.');
    await allow(tab);
    await tab.send('Network.emulateNetworkConditions', { offline: false, latency: 0, downloadThroughput: -1, uploadThroughput: -1 });
    await press(tab, 'Try again');
    await shows(tab, 'Home network');
    return tab;
  },

  'an index.html of older software, out of the browser\'s memory: the page is loaded again by itself': async () => {
    const tab = await browser.tab();
    // As in web/, so without a version in its addresses, and without something that the script looks for.
    const old = readFileSync(join(web, 'index.html'), 'utf8').replace(/<div id="nostorage"[\s\S]*?\n<\/div>\n/, '');
    let given = 0;
    const handler = ({ method, params, sessionId }) => {
      if (method !== 'Fetch.requestPaused' || sessionId !== tab.sessionId) return;
      if (given++) tab.send('Fetch.continueRequest', { requestId: params.requestId });
      else {
        tab.send('Fetch.fulfillRequest', {
          requestId: params.requestId, responseCode: 200, body: Buffer.from(old).toString('base64'),
          responseHeaders: [{ name: 'Content-Type', value: 'text/html; charset=utf-8' }],
        });
      }
    };
    browser.handlers.add(handler);
    await tab.send('Fetch.enable', { patterns: [{ urlPattern: mock.url }] });
    await tab.send('Page.navigate', { url: mock.url });
    await shows(tab, 'Values');
    browser.handlers.delete(handler);
    assert.equal(given, 2, 'index.html was asked for twice');
    assert.deepEqual([...versions(tab)], [await build()]);
    return tab;
  },

  'a file that every page needs does not come: there is a way out': async () => {
    const tab = await browser.tab();
    await tab.send('Network.setBlockedURLs', { urls: ['*/js/api.js'] });
    await tab.send('Page.navigate', { url: mock.url });
    await tab.until("getComputedStyle(document.querySelector('#view .late')).visibility === 'visible'", 'the text of index.html', 20000);
    await allow(tab);
    await tab.run("document.querySelector('#view .late a').click()");
    await shows(tab, 'Values');
    return tab;
  },
};

let wrong = 0;
try {
  for (const [name, play] of Object.entries(CASES)) {
    try {
      await update();  // a version of which the browser has no files yet
      await (await play()).close();
      console.log(`ok     ${name}`);
    } catch (e) {
      wrong++;
      console.log(`WRONG  ${name}\n       ${e.message}`);
    }
  }
} finally {
  await browser.close();
  mock.stop();
  rmSync(join(web, '..'), { recursive: true, force: true });
}
process.exitCode = wrong ? 1 : 0;
