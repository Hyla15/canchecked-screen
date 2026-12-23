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
// A connection that is not there after this long never comes: a phone that lost the Wi-Fi
// halfway leaves it "connecting" for minutes.
export const CONNECT_MS = 15000;

export class LiveConnection {
  // `getKey()`: the live key of the dashboard (GET /api/info), a promise. It goes as the first
  // message; the dashboard sends nothing before it, so another website that opens this
  // connection gets no values.
  constructor(url, getKey) {
    this.url = url;
    this.getKey = getKey;
    this.paused = false;
    this.ws = null;
    this.state = 'connecting';
    this.attempt = 0;
    this.listeners = new Set();
    this.stateListeners = new Set();
    this.last = null;
    this.lastAt = 0;  // the last sign of life of this connection, or when it was begun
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

  // No connection until resume(): the dashboard does not let this device in.
  pause() {
    this.paused = true;
    clearTimeout(this.timer);
    this.drop();
    this.setState('paused');
  }

  resume() {
    this.paused = false;
    this.reconnectNow();
  }

  setState(s) {
    if (s === this.state) return;
    this.state = s;
    for (const fn of this.stateListeners) fn(s);
  }

  connect() {
    clearTimeout(this.timer);
    if (this.paused) return;
    let ws;
    try {
      ws = new WebSocket(this.url);
    } catch (e) {
      this.scheduleReconnect();
      return;
    }
    this.ws = ws;
    this.lastAt = Date.now();
    this.setState(this.attempt === 0 && !this.last ? 'connecting' : 'reconnecting');
    ws.onopen = () => {
      this.attempt = 0;
      this.lastAt = Date.now();
      this.setState('open');
      this.sendKey(ws);
    };
    ws.onmessage = (e) => {
      let msg;
      try { msg = JSON.parse(e.data); } catch (err) { return; }
      if (!msg || typeof msg !== 'object') return;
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

  async sendKey(ws) {
    try {
      const key = await this.getKey();
      // Firmware from before the key has none, and sends its values anyway.
      if (key && this.ws === ws) ws.send(JSON.stringify({ t: 'key', key }));
    } catch (e) {
      if (this.ws === ws) ws.close();  // no answer: try again with a new connection
    }
  }

  scheduleReconnect() {
    this.setState('reconnecting');
    clearTimeout(this.timer);
    this.timer = setTimeout(() => this.connect(), reconnectDelay(this.attempt++));
  }

  reconnectNow() {
    this.attempt = 0;
    this.drop();
    this.connect();
  }

  drop() {
    const old = this.ws;
    this.ws = null;
    try { if (old) old.close(); } catch (e) { /* ignore */ }
  }

  checkSilence() {
    if (this.ws && Date.now() - this.lastAt > (this.state === 'open' ? SILENCE_MS : CONNECT_MS)) this.reconnectNow();
  }
}
