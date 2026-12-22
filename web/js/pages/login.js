// What shows instead of the page when the dashboard keeps it locked: this device is not on the
// dashboard's own Wi-Fi. Either the password for the page is asked, or it is closed here.
// Logging in answers a one-time challenge of the dashboard: the password itself is not sent
// (dash::LoginChallenges).

import { api, setKey } from '../api.js';
import { loginAnswer } from '../profile/sha256.js';
import { field, focusOn, h, passwordInput } from '../ui.js';

// The key for the page, after answering a challenge of the dashboard with `password`.
export async function logIn(password) {
  const challenge = await api('POST', '/api/login/challenge');
  const answer = loginAnswer(password, challenge);
  return (await api('POST', '/api/login', { challenge: challenge.challenge, answer })).key;
}

const OWN_WIFI = 'On the dashboard\'s own Wi-Fi the page opens without a password. It comes on when you switch the ignition on.';

// `lock`: "login" or "closed" (ApiError.lock). `onOpen` is called once the page may be used, or
// is worth another try.
export function lockCard(lock, onOpen) {
  if (lock === 'closed') {
    return h('section', { class: 'card stack' },
      h('h2', null, 'The page is closed on this network'),
      h('p', null, 'Anybody on this network could change the dashboard, so the page only opens here after you allow it.'),
      h('p', { class: 'muted' }, 'Connect this device to the dashboard\'s own Wi-Fi, open http://192.168.4.1/ and turn on "Open the page from these networks too" on the Network tab. If that Wi-Fi is not there, switch the ignition off and on again: it can turn off some minutes after the start.'),
      h('div', { class: 'row end' }, h('button', { class: 'primary', onclick: onOpen }, 'Try again')));
  }
  const pw = passwordInput({ autocomplete: 'current-password', maxLength: 64, onkeydown: (e) => { if (e.key === 'Enter') submit(); } });
  const message = h('p', { class: 'small', role: 'alert', style: { color: 'var(--danger)' }, hidden: true });
  const button = h('button', { class: 'primary', onclick: submit }, 'Log in');

  async function submit() {
    if (button.disabled) return;
    button.disabled = true;
    button.textContent = 'Logging in…';  // a slow phone needs a moment for the answer
    message.hidden = true;
    try {
      const key = await logIn(pw.input.value);
      if (key) setKey(key);
      onOpen();
    } catch (e) {
      message.textContent = e.message;
      message.hidden = false;
      focusOn(pw.input);
    } finally {
      button.disabled = false;
      button.textContent = 'Log in';
    }
  }

  return h('section', { class: 'card stack' },
    h('h2', null, 'Log in'),
    h('p', { class: 'muted' }, 'This device is not on the dashboard\'s own Wi-Fi. Enter the password you chose for the page on the Network tab; this device is remembered.'),
    field('Password for the page', pw.el),
    message,
    h('div', { class: 'row end' }, button),
    h('p', { class: 'small muted' }, OWN_WIFI));
}
