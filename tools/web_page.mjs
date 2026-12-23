// The web page as the firmware holds it, for the mock server: the same as tools/web_page.py, where it says what is done
// with web/ and why. test/js/web_page.test.mjs compares the two: change both. And how the firmware answers a request for
// one of its files (handleStatic in src/web/server.cpp).

import { createHash } from 'node:crypto';
import { readdir, readFile, stat } from 'node:fs/promises';
import { join, posix, sep } from 'node:path';

const TYPES = {
  '.html': 'text/html; charset=utf-8', '.css': 'text/css; charset=utf-8', '.js': 'text/javascript; charset=utf-8',
  '.mjs': 'text/javascript; charset=utf-8', '.json': 'application/json', '.svg': 'image/svg+xml', '.png': 'image/png',
  '.ico': 'image/x-icon', '.webmanifest': 'application/manifest+json', '.txt': 'text/plain; charset=utf-8',
};
const INDEX = '/index.html';
const START = '/js/app.js';
const STATIC_IMPORT = /^(?:import|export)\b[^'";]*?\bfrom\s*['"]([^'"]+)['"]|^import\s*['"]([^'"]+)['"]/gm;
const LATER_IMPORT = /\bimport\(\s*['"](\.[^'"]*\/[^'"]+)['"]\s*\)/g;
const ADDRESS = /\b(href|src)="\/(js|css)\//g;

const sha256 = (data) => createHash('sha256').update(data).digest('hex');
export const typeOf = (path) => TYPES[posix.extname(path).toLowerCase()];

/** { path, full } of the files of the page in `folder`, sorted by path. */
async function filesIn(folder) {
  const found = [];
  const walk = async (dir) => {
    for (const e of await readdir(dir, { withFileTypes: true })) {
      if (e.name.startsWith('.')) continue;
      const full = join(dir, e.name);
      if (e.isDirectory()) await walk(full);
      else if (typeOf(e.name)) found.push({ full, path: full.slice(folder.length).split(sep).join('/') });
    }
  };
  await walk(folder);
  return found.sort((a, b) => (a.path < b.path ? -1 : 1));
}

function fingerprint(files) {
  const h = createHash('sha256');
  for (const [path, content] of files) h.update(`${path} ${sha256(content)}\n`);
  return h.digest('hex').slice(0, 12);
}

/** The files that `path` imports, in their order; those of an import("...") with LATER_IMPORT. */
export function importsOf(files, path, pattern = STATIC_IMPORT) {
  const out = new Set();
  for (const [, one, two] of files.get(path).toString('utf8').matchAll(pattern)) {
    const to = posix.join(posix.dirname(path), one || two);
    if (!files.has(to)) throw new Error(`web${path} imports ${one || two}, which is not there`);
    out.add(to);
  }
  return [...out];
}

/** `path` and everything it needs to run, the nearest first. */
export function neededBy(files, path) {
  const out = new Set([path]);
  for (const f of out) for (const i of importsOf(files, f)) out.add(i);
  return [...out];
}

/** What `path` needs besides `have`, in steps: a file comes after everything it imports. */
function stepsTo(files, path, have) {
  const step = new Map();
  const place = (f, above) => {
    if (above.includes(f)) throw new Error(`web${f} imports itself, by way of others`);
    if (!step.has(f)) {
      const below = importsOf(files, f).filter((i) => !have.includes(i)).map((i) => place(i, [...above, f]));
      step.set(f, 1 + Math.max(-1, ...below));
    }
    return step.get(f);
  };
  const last = place(path, []);
  return Array.from({ length: last + 1 }, (_, n) => [...step.keys()].filter((f) => step.get(f) === n).sort());
}

function indexOf(files, build) {
  const first = neededBy(files, START);
  const lines = first.map((f) => `<link rel="modulepreload" href="${f}">`);
  for (const f of first) {
    for (const tab of importsOf(files, f, LATER_IMPORT)) {
      lines.push(`<meta name="later" content="${stepsTo(files, tab, first).map((s) => s.join(' ')).join(',')}">`);
    }
  }
  const parts = files.get(INDEX).toString('utf8').split('</head>');
  if (parts.length !== 2) throw new Error(`web${INDEX} needs one </head>, to put the lists before`);
  return Buffer.from(parts.join(`${lines.join('\n')}\n</head>`).replace(ADDRESS, (_, name, dir) => `${name}="/v/${build}/${dir}/`));
}

/** { build, files }: a Map of path to content, without /v/<build>, and index.html as it is sent. */
export async function readPage(folder) {
  const files = new Map();
  for (const { path, full } of await filesIn(folder)) files.set(path, await readFile(full));
  const build = fingerprint(files);
  files.set(INDEX, indexOf(files, build));
  return { build, files };
}

// What index.html named before its addresses had the build in them (up to 0.9.1): a browser can still have that one.
export const OLD_ADDRESSES = ['/js/app.js', '/css/app.css'];

/** The files of the page, for whoever asks. It is read again when somebody opens it after a file was changed. */
export class WebPage {
  constructor(folder) {
    this.folder = folder;
    this.state = '';
  }

  get build() { return this.page.build; }

  async refresh() {
    const files = await Promise.all((await filesIn(this.folder)).map(async ({ path, full }) => {
      const { mtimeMs, size } = await stat(full);
      return `${path} ${mtimeMs} ${size}`;
    }));
    const state = files.join('\n');
    if (state === this.state) return;
    this.page = await readPage(this.folder);
    this.state = state;
  }

  /** The answer to a GET of `path`: { status, headers, body }. Null: there is no such file. */
  async answer(path, { ifNoneMatch } = {}) {
    if (path === '/' || path === INDEX) {
      await this.refresh();
      return this.send(INDEX, 'no-cache', ifNoneMatch);
    }
    const own = `/v/${this.build}`;
    if (OLD_ADDRESSES.includes(path)) {
      return { status: 302, headers: { Location: own + path, 'Cache-Control': 'no-store' }, body: 'Moved' };
    }
    const file = path.startsWith(`${own}/`) ? path.slice(own.length) : '';
    if (file === INDEX || !this.page.files.has(file)) return null;
    return this.send(file, 'public, max-age=31536000, immutable', ifNoneMatch);
  }

  send(file, keep, ifNoneMatch) {
    const content = this.page.files.get(file);
    const headers = { 'Cache-Control': keep, ETag: `"${sha256(content).slice(0, 16)}"` };
    if (ifNoneMatch === headers.ETag) return { status: 304, headers, body: '' };
    return { status: 200, headers: { ...headers, 'Content-Type': typeOf(file) }, body: content };
  }
}
