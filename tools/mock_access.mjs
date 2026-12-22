// Who may use the page on another network than the dashboard's own Wi-Fi, for the mock server: the same as
// dash::Sessions, dash::Challenges and dash::LastAnswers (dashcore/page_session.h) with
// src/web/coded_request.cpp around them. With Node's own crypto, so the page is not tested against itself.

import { createHash, createHmac, pbkdf2Sync, randomBytes, timingSafeEqual } from 'node:crypto';

const random = (bytes) => randomBytes(bytes).toString('hex');
const sha256 = (data) => createHash('sha256').update(data).digest('hex');
const hmac = (keyHex, text) => createHmac('sha256', Buffer.from(keyHex, 'hex')).update(text, 'utf8').digest('hex');
const same = (given, expected) => typeof given === 'string' && given.length === expected.length
  && timingSafeEqual(Buffer.from(given), Buffer.from(expected));

const CHALLENGE_MS = 30000;
const USED_CHALLENGES = 16;
const WINDOW = 256;
const SESSIONS = 16;
const ANSWERS = 8;
const ANSWER_BYTES = 512;

// The requests whose content is read, as routeWithContent() in src/web: any other with a code is
// refused when it has some. test/js/request_content.test.mjs compares the two.
export const WITH_CONTENT = new Set([
  'PUT /api/screen', 'POST /api/preview', 'POST /api/page', 'POST /api/nav', 'PUT /api/startup/custom', 'PUT /api/device',
  'POST /api/login', 'POST /api/session', 'PUT /api/wifi', 'POST /api/wifi/join', 'POST /api/update', 'POST /api/update/install',
  'POST /api/update/previous', 'POST /api/demo', 'POST /api/storage/erase', 'POST /api/time', 'POST /api/profiles/active',
  'PUT /api/profiles/file', 'POST /api/profiles/commit', 'POST /api/profiles/builtin', 'PUT /api/background/*',
]);

// The password for the page as src/net/page_password.cpp keeps it (dash::PageAccess): a salted PBKDF2
// hash (the salt goes in as its hex text), and new `devices`.
export function pageAccess(password) {
  const salt = random(16);
  const rounds = 100000;
  return { salt, hash: pbkdf2Sync(password, salt, rounds, 32, 'sha256').toString('hex'), rounds, devices: newDevices() };
}
export const newDevices = () => random(16);

export class Access {
  // `page()`: the dash::PageAccess of now.
  constructor(page) {
    this.page = page;
    this.restart();
  }

  // Everything here is in the dashboard's memory only.
  restart() {
    this.challengeKey = random(32);
    this.usedChallenges = [];
    this.wrongLogins = 0;
    this.wrongLoginAt = 0;
    this.forget();
  }

  // Whoever may use the page has changed.
  forget() {
    this.sessions = [];  // { id, key, top, used }, the one used last at the end
    this.answers = [];   // { session, counter, whole, status, answer }
    this.running = new Map();  // a change that is not answered yet: its code -> a promise
  }

  challenge() {
    const made = (Date.now() >>> 0).toString(16).padStart(8, '0') + random(12);
    return made + this.challengeCode(made);
  }

  challengeCode(made) {
    return hmac(this.challengeKey, `mx5dash challenge\n${made}`).slice(0, 32);
  }

  challengeIsOpen(text) {
    if (typeof text !== 'string' || !/^[0-9a-f]{64}$/.test(text)) return false;
    const made = text.slice(0, 32);
    return same(text.slice(32), this.challengeCode(made)) && !this.usedChallenges.includes(text)
      && ((Date.now() - parseInt(made.slice(0, 8), 16)) >>> 0) < CHALLENGE_MS;
  }

  useChallenge(text) {
    this.usedChallenges = [...this.usedChallenges, text].slice(-USED_CHALLENGES);
  }

  // The answer to POST /api/login: [status, JSON]. As postLogin in src/web/api_system.cpp.
  logIn({ challenge, proof } = {}) {
    const no = (status, error) => [status, { ok: false, error }];
    if (typeof challenge !== 'string' || typeof proof !== 'string' || !challenge || !proof) {
      return no(400, "This page is older than the dashboard's software: reload it.");
    }
    const wait = this.wrongLogins >= 5 ? this.wrongLoginAt + 60000 - Date.now() : 0;
    if (wait > 0) return no(429, `Too many wrong passwords. Try again in ${Math.ceil(wait / 1000)} s.`);
    if (this.wrongLogins >= 5) this.wrongLogins = 0;
    if (!this.challengeIsOpen(challenge)) return no(409, 'Logging in took too long. Try again.');
    const { hash, devices } = this.page();
    if (!same(proof, hmac(hash, `mx5dash login\n${challenge}`))) {
      this.wrongLogins++;
      this.wrongLoginAt = Date.now();
      return no(403, 'That is not the password.');
    }
    this.useChallenge(challenge);
    this.wrongLogins = 0;
    return [200, { ok: true, devices }];
  }

  // The answer to POST /api/session.
  startSession({ challenge, proof } = {}) {
    if (!this.challengeIsOpen(challenge)) return this.needsSession();
    const { hash, devices } = this.page();
    const secret = hmac(hash, `mx5dash device\n${devices}`);
    if (!same(proof, hmac(secret, `mx5dash session\n${challenge}`))) return this.locked('login', 'Log in again.');
    this.useChallenge(challenge);
    const id = random(8);
    this.sessions = [...this.sessions, { id, key: hmac(secret, `mx5dash key\n${challenge}\n${id}`), top: 0, used: new Set() }].slice(-SESSIONS);
    return [200, { ok: true, session: id }];
  }

  locked(lock, error) {
    return [401, { ok: false, error, lock, challenge: this.challenge() }];
  }

  needsSession() {
    return this.locked('session', 'The dashboard did not accept this request, and nothing was changed. Reload this page and try again.');
  }

  // Looks at the code of a request: { state: 'none' | 'unknown' | 'repeated' | 'right', ... }.
  check(req) {
    const header = req.headers['x-dash-code'];
    if (!header) return { state: 'none' };
    const parts = /^([0-9a-f]{16})\.([1-9]\d{0,9})\.([0-9a-f]{64})\.([0-9a-f]{64})$/.exec(header);
    if (!parts) return { state: 'unknown' };
    const [, id, number, content, code] = parts;
    const counter = Number(number);
    const session = this.sessions.find((s) => s.id === id);
    if (!session || counter > 0xffffffff) return { state: 'unknown' };
    const text = [req.method, req.url, req.headers['content-type'] || '', counter, content].join('\n');
    if (!same(code, hmac(session.key, text))) return { state: 'unknown' };
    const coded = { access: this, id: `${id}.${counter}`, content, change: req.method !== 'GET' };
    if (counter + WINDOW <= session.top || session.used.has(counter)) return { ...coded, state: 'repeated' };
    session.used.add(counter);
    session.top = Math.max(session.top, counter);
    for (const n of session.used) if (n + WINDOW <= session.top) session.used.delete(n);
    this.sessions = [...this.sessions.filter((s) => s !== session), session];
    coded.done = new Promise((resolve) => { coded.finish = resolve; });
    this.running.set(coded.id, coded.done);
    return { ...coded, state: 'right' };
  }

  // The answer to a request that was here before: with what came of the first one, when that is known.
  async repeated({ id }) {
    await this.running.get(id);  // the firmware does one at a time
    const first = this.answers.find((a) => a.id === id);
    if (first && !first.whole) return this.needsSession();
    return [409, {
      ok: false, error: 'The dashboard got this request before, but its answer got lost. Look whether the change is there, and try again if it is not.',
      lock: 'repeat', ...(first ? { first: { status: first.status, answer: first.answer } } : {}),
    }];
  }

  // The content of a request with a right code, before anything is done with it: [status, JSON] when it is
  // refused, or null with the content in `req.content`.
  async readContent(req, coded, route) {
    const chunks = [];
    try {
      for await (const chunk of req) chunks.push(chunk);
    } catch (e) {
      this.keep(coded, { whole: false });
      return [408, { ok: false, error: 'The upload broke off. Nothing was changed; try again.' }];
    }
    const content = Buffer.concat(chunks);
    if (sha256(content) !== coded.content || (content.length && !WITH_CONTENT.has(route))) {
      this.keep(coded, { whole: false });
      return [400, { ok: false, error: 'What arrived is not what was sent. Nothing was changed; try again.' }];
    }
    req.content = content;
    return null;
  }

  // The answer that is sent to a request with a right code, for when the browser asks the same again.
  answered(coded, status, answer) {
    if (coded.change && !this.answers.some((a) => a.id === coded.id) && JSON.stringify(answer).length <= ANSWER_BYTES) {
      this.keep(coded, { whole: true, status, answer });
    }
    this.running.delete(coded.id);
    coded.finish();
  }

  keep({ id }, answer) {
    this.answers = [...this.answers, { id, ...answer }].slice(-ANSWERS);
  }
}
