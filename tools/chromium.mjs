// A real Chromium for the scripts that look at the web page as a phone gets it (page_speed.mjs, page_update.mjs), without
// packages: it speaks the DevTools protocol over a pipe. Chrome, Edge or Chromium is found by itself, or the environment
// variable CHROME says where it is. And the mock server to show it.

import { spawn } from 'node:child_process';
import { existsSync, mkdtempSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';

import { root } from './cli.mjs';

const QUIET_MS = 1500;  // so long without a request: everything is there
const PHONE = { width: 393, height: 852, deviceScaleFactor: 2, mobile: true };

export function findChrome() {
  const { env, platform } = process;
  const places = platform === 'win32'
    ? [env.ProgramFiles, env['ProgramFiles(x86)'], env.LOCALAPPDATA].filter(Boolean)
      .flatMap((d) => [join(d, 'Google/Chrome/Application/chrome.exe'), join(d, 'Microsoft/Edge/Application/msedge.exe')])
    : ['/usr/bin/google-chrome', '/usr/bin/chromium', '/usr/bin/chromium-browser',
      '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome'];
  const found = [env.CHROME, ...places].find((p) => p && existsSync(p));
  if (!found) throw new Error('No Chrome was found: say where it is with the environment variable CHROME.');
  return found;
}

/** A browser that was never anywhere. `chrome`: where its program is; without it, the one that is found. */
export class Browser {
  constructor(chrome = findChrome()) {
    this.profile = mkdtempSync(join(tmpdir(), 'dash-page-'));
    this.child = spawn(chrome, ['--headless=new', '--remote-debugging-pipe', `--user-data-dir=${this.profile}`, '--no-first-run',
      '--no-default-browser-check', '--no-proxy-server' /* looking for one takes a second */, '--disable-extensions',
      '--disable-background-networking', '--disable-sync', '--disable-component-update', 'about:blank'], { stdio: ['ignore', 'ignore', 'ignore', 'pipe', 'pipe'] });
    this.waiting = new Map();
    this.handlers = new Set();
    this.id = 0;
    let rest = '';
    this.child.stdio[4].setEncoding('utf8').on('data', (text) => {
      const parts = (rest + text).split('\0');
      rest = parts.pop();
      for (const part of parts) this.take(JSON.parse(part));
    });
  }

  take(msg) {
    if (!msg.id) {
      for (const fn of [...this.handlers]) fn(msg);
      return;
    }
    const { resolve, reject } = this.waiting.get(msg.id);
    this.waiting.delete(msg.id);
    if (msg.error) reject(new Error(msg.error.message));
    else resolve(msg.result);
  }

  send(method, params = {}, sessionId = undefined) {
    const id = ++this.id;
    this.child.stdio[3].write(`${JSON.stringify({ id, method, params, sessionId })}\0`);
    return new Promise((resolve, reject) => { this.waiting.set(id, { resolve, reject }); });
  }

  // An empty tab, on a phone `cpu` times as slow as this computer. `watch`: a function that runs in every page before
  // anything of its own.
  async tab({ cpu = 1, watch = null } = {}) {
    const { targetId } = await this.send('Target.createTarget', { url: 'about:blank' });
    const { sessionId } = await this.send('Target.attachToTarget', { targetId, flatten: true });
    const tab = new Tab(this, targetId, sessionId);
    this.handlers.add(tab.handler);
    await tab.send('Page.enable');
    await tab.send('Network.enable');
    await tab.send('Emulation.setDeviceMetricsOverride', PHONE);
    await tab.send('Emulation.setCPUThrottlingRate', { rate: cpu });
    if (watch) await tab.send('Page.addScriptToEvaluateOnNewDocument', { source: `(${watch})()` });
    return tab;
  }

  async close() {
    const gone = new Promise((r) => { this.child.once('exit', r); });
    await this.send('Browser.close').catch(() => {});
    await gone;
    // Windows lets go of the files a little later.
    rmSync(this.profile, { recursive: true, force: true, maxRetries: 10, retryDelay: 200 });
  }
}

/** One of its tabs. Since forget(): `requests` that went over the network, and `asked`, the address of every one, also from the cache. */
export class Tab {
  constructor(browser, targetId, sessionId) {
    Object.assign(this, { browser, targetId, sessionId });
    this.forget();
    this.handler = (msg) => { if (msg.sessionId === sessionId) this.take(msg); };
  }

  send(method, params) { return this.browser.send(method, params, this.sessionId); }

  forget() {
    this.requests = new Map();
    this.asked = [];
    this.lastAt = performance.now();
  }

  take({ method, params }) {
    if (method === 'Network.requestWillBeSent' && /^http/.test(params.request.url)) {
      this.asked.push(params.request.url);
      this.requests.set(params.requestId, { url: params.request.url, at: params.timestamp, bytes: 0, open: true });
    }
    const r = params && this.requests.get(params.requestId);
    if (!r) return;
    this.lastAt = performance.now();
    if (method === 'Network.requestServedFromCache') this.requests.delete(params.requestId);
    else if (method === 'Network.responseReceived' && params.response.fromDiskCache) this.requests.delete(params.requestId);
    else if (method === 'Network.responseReceivedExtraInfo') r.status = params.statusCode;
    else if (method === 'Network.loadingFinished') Object.assign(r, { bytes: params.encodedDataLength, open: false, end: params.timestamp });
    else if (method === 'Network.loadingFailed') Object.assign(r, { open: false, end: params.timestamp, failed: params.errorText });
  }

  async run(expression) {
    const { result, exceptionDetails } = await this.send('Runtime.evaluate', { expression, awaitPromise: true, returnByValue: true });
    if (exceptionDetails) throw new Error(exceptionDetails.exception?.description || exceptionDetails.text);
    return result.value;
  }

  async until(expression, what, ms = 60000) {
    for (const end = performance.now() + ms; ;) {
      const v = await this.run(expression).catch(() => null);  // between two pages there is nothing to ask
      if (v) return v;
      if (performance.now() > end) throw new Error(`Waited ${ms / 1000} s for ${what}.`);
      await new Promise((r) => { setTimeout(r, 20); });
    }
  }

  async quiet() {
    while (performance.now() - this.lastAt < QUIET_MS || [...this.requests.values()].some((r) => r.open)) {
      await new Promise((r) => { setTimeout(r, 50); });
    }
  }

  async close() {
    this.browser.handlers.delete(this.handler);
    await this.browser.send('Target.closeTarget', { targetId: this.targetId });
  }
}

/** The mock server on any free port, with `options` as on its command line. Resolves to { url, stop() }. */
export async function startMock(options = []) {
  const child = spawn(process.execPath, [join(root, 'tools/mock_server.mjs'), '0', ...options], { stdio: ['ignore', 'pipe', 'inherit'] });
  const url = await new Promise((resolve, reject) => {
    let out = '';
    child.stdout.on('data', (chunk) => {
      out += chunk;
      const found = /http:\/\/localhost:\d+\//.exec(out);
      if (found) resolve(found[0]);
    });
    child.once('exit', (code) => reject(new Error(`The mock server stopped (${code}): ${out}`)));
  });
  return { url, stop: () => child.kill() };
}
