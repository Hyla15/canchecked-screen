// Live connection (WebSocket /ws). Reconnects by itself: phones drop a Wi-Fi without
// internet, lock the screen or switch to mobile data, and the page must just carry on.

// Wait before reconnect attempt n (0-based): 0.5 s, 1 s, 2 s, then every 4 s.
export function reconnectDelay(attempt) {
  return Math.min(4000, 500 * 2 ** Math.max(0, attempt));
}

// The dashboard sends every 100 ms (every second while it installs an update, and less to a
// client that cannot keep up); this long without a message means the link is dead. Not
// shorter: on a weak Wi-Fi, TCP waits seconds before it sends a lost packet again, and a
// new connection over that link takes longer than waiting for the old one.
export const SILENCE_MS = 8000;

export class LiveConnection {
  constructor(url) {
    this.url = url;
    this.ws = null;
    this.state = 'connecting';
    this.attempt = 0;
    this.listeners = new Set();
    this.stateListeners = new Set();
    this.last = null;
    this.lastAt = 0;
    this.timer = null;
    this.watchdog = null;
  }

  start() {
    this.connect();
    this.watchdog = setInterval(() => this.checkSilence(), 1000);
    document.addEventListener('visibilitychange', () => {
      // Back from the lock screen: do not wait for the backoff.
      if (document.visibilityState === 'visible' && this.state !== 'open') this.reconnectNow();
    });
    window.addEventListener('online', () => this.reconnectNow());
  }

  on(fn) {
    this.listeners.add(fn);
    if (this.last) fn(this.last);
    return () => this.listeners.delete(fn);
  }

  onState(fn) {
    this.stateListeners.add(fn);
    fn(this.state);
    return () => this.stateListeners.delete(fn);
  }

  send(obj) {
    if (this.ws && this.ws.readyState === WebSocket.OPEN) {
      this.ws.send(JSON.stringify(obj));
      return true;
    }
    return false;
  }

  setState(s) {
    if (s === this.state) return;
    this.state = s;
    for (const fn of this.stateListeners) fn(s);
  }

  connect() {
    clearTimeout(this.timer);
    let ws;
    try {
      ws = new WebSocket(this.url);
    } catch (e) {
      this.scheduleReconnect();
      return;
    }
    this.ws = ws;
    this.setState(this.attempt === 0 && !this.last ? 'connecting' : 'reconnecting');
    ws.onopen = () => {
      this.attempt = 0;
      this.lastAt = Date.now();
      this.setState('open');
    };
    ws.onmessage = (e) => {
      let msg;
      try { msg = JSON.parse(e.data); } catch (err) { return; }
      this.lastAt = Date.now();
      if (msg.t === 'live') this.last = msg;
      for (const fn of this.listeners) fn(msg);
    };
    ws.onclose = () => {
      if (this.ws !== ws) return;
      this.ws = null;
      this.scheduleReconnect();
    };
    ws.onerror = () => { try { ws.close(); } catch (e) { /* closing anyway */ } };
  }

  scheduleReconnect() {
    this.setState('reconnecting');
    clearTimeout(this.timer);
    this.timer = setTimeout(() => this.connect(), reconnectDelay(this.attempt++));
  }

  reconnectNow() {
    this.attempt = 0;
    if (this.ws) {
      const old = this.ws;
      this.ws = null;
      try { old.close(); } catch (e) { /* ignore */ }
    }
    this.connect();
  }

  checkSilence() {
    if (this.state === 'open' && Date.now() - this.lastAt > SILENCE_MS) this.reconnectNow();
  }
}
