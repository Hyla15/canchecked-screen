// Puts the dashboard's speed in front of a mock server, so that the web page loads as it does over the dashboard's
// Wi-Fi: one request at a time, a fixed cost for each, a bandwidth and a round trip.
//
//   node tools/slow_link.mjs http://localhost:8466/ [port] [--request=12] [--kbps=600] [--rtt=10]
//
// (default port 8481) then open the address it prints. --request: ms that the dashboard is busy with one request;
// --kbps: kilobytes a second; --rtt: ms of a round trip, twice for the first request of a connection.
// tools/page_speed.mjs measures through it. What it does not do: lost packets, the 10 connections at most, and the
// WebSocket goes straight through.

import { createHash } from 'node:crypto';
import { Agent, createServer, request } from 'node:http';
import { connect } from 'node:net';
import { gzipSync } from 'node:zlib';

import { isMain } from './cli.mjs';

const HEADERS = 350;  // bytes of an answer's headers, about

export const DASHBOARD = { request: 12, kbps: 600, rtt: 10 };

// setTimeout alone is up to 16 ms late on Windows.
async function until(at) {
  const left = at - performance.now();
  if (left > 20) await new Promise((r) => { setTimeout(r, left - 18); });
  while (performance.now() < at) await new Promise((r) => { setImmediate(r); });
}

// The page's files as the firmware sends them (src/web/server.cpp), when the server behind did not: gzipped, and "not
// modified" for what the browser has.
function asFirmware(req, res, body) {
  if (new URL(req.url, 'http://localhost').pathname.startsWith('/api/') || res.status !== 200) return { ...res, body };
  const headers = { ...res.headers };
  if (!headers['content-encoding']) {
    body = gzipSync(body, { level: 9 });
    headers['content-encoding'] = 'gzip';
  }
  headers.etag ||= `"${createHash('sha256').update(body).digest('hex').slice(0, 16)}"`;
  if (req.headers['if-none-match'] !== headers.etag) return { ...res, headers, body };
  delete headers['content-encoding'];
  return { status: 304, headers, body: Buffer.alloc(0) };
}

/** Starts it in front of `target`. Returns { url, requests, stop() }; `requests`: [{ method, path, status, bytes }]. */
export async function slowLink(target, { port = 0, request: requestMs, kbps, rtt } = DASHBOARD) {
  const { hostname, port: targetPort } = new URL(target);
  const agent = new Agent({ keepAlive: true });
  const requests = [];
  let busyUntil = 0;

  const fetchThere = (req, content) => new Promise((resolve, reject) => {
    const there = request({ hostname, port: targetPort, method: req.method, path: req.url, headers: req.headers, agent }, (res) => {
      const chunks = [];
      res.on('data', (c) => chunks.push(c));
      res.on('error', reject);
      res.on('end', () => {
        const { 'transfer-encoding': _, connection: __, 'keep-alive': ___, ...headers } = res.headers;
        resolve(asFirmware(req, { status: res.statusCode, headers }, Buffer.concat(chunks)));
      });
    });
    there.on('error', reject);
    there.end(content);
  });

  const server = createServer(async (req, res) => {
    const arrives = performance.now() + rtt / 2 + (req.socket.greeted ? 0 : rtt);
    req.socket.greeted = true;
    try {
      const chunks = [];
      for await (const c of req) chunks.push(c);
      const answer = await fetchThere(req, Buffer.concat(chunks));
      const bytes = HEADERS + answer.body.length;
      busyUntil = Math.max(busyUntil, arrives) + requestMs + bytes / kbps;
      requests.push({ method: req.method, path: req.url, status: answer.status, bytes });
      await until(busyUntil + rtt / 2);
      delete answer.headers['content-length'];
      res.writeHead(answer.status, answer.status === 304 ? answer.headers : { ...answer.headers, 'content-length': answer.body.length });
      res.end(answer.body);
    } catch (e) {
      req.socket.destroy();  // the server behind is gone or restarts
    }
  });
  server.on('upgrade', (req, socket, head) => {
    const there = connect(Number(targetPort), hostname, () => {
      there.write(`${req.method} ${req.url} HTTP/1.1\r\n${Object.entries(req.headers).map(([k, v]) => `${k}: ${v}\r\n`).join('')}\r\n`);
      there.write(head);
      there.pipe(socket).pipe(there);
    });
    for (const [one, other] of [[there, socket], [socket, there]]) {
      one.on('error', () => other.destroy());
      one.on('close', () => other.destroy());
    }
  });
  await new Promise((resolve, reject) => { server.once('error', reject).listen(port, resolve); });
  return {
    url: `http://localhost:${server.address().port}/`,
    requests,
    stop() {
      server.close();
      server.closeAllConnections();
      agent.destroy();
    },
  };
}

if (isMain(import.meta.url)) {
  const args = process.argv.slice(2);
  const target = args.find((a) => a.startsWith('http://'));
  if (!target) throw new Error('Usage: node tools/slow_link.mjs http://localhost:8466/ [port] [--request=12] [--kbps=600] [--rtt=10]');
  const link = { ...DASHBOARD, port: Number(args.find((a) => /^\d+$/.test(a)) ?? 8481) };
  for (const name of Object.keys(DASHBOARD)) link[name] = Number(args.find((a) => a.startsWith(`--${name}=`))?.split('=')[1] ?? link[name]);
  const { url } = await slowLink(target, link);
  console.log(`${target} at the speed of the dashboard: ${url}`);
}
