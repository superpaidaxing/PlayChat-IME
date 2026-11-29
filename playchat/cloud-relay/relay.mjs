// PlayChat cloud relay: IME worker -> (nginx TLS) -> this process on 127.0.0.1 -> MiniMax.
// The MiniMax key lives only here (env). Clients carry a revocable PlayChat token.
// Node 16+ compatible, no dependencies.
import crypto from 'node:crypto';
import fs from 'node:fs';
import http from 'node:http';
import path from 'node:path';
import { translateCloud, glossary, sanitizeHints } from './minimax.mjs';

const env = process.env;
const PORT = Number(env.PLAYCHAT_PORT || 8795);
const KEY = env.MINIMAX_API_KEY || '';
const TOKENS = (env.PLAYCHAT_TOKENS || '').split(',').map(s => s.trim()).filter(s => s.length >= 24);
const MODEL = env.PLAYCHAT_MODEL || undefined;
const UPSTREAM = env.PLAYCHAT_UPSTREAM || undefined;            // tests only
const DAILY_CAP = Number(env.PLAYCHAT_DAILY_CAP || 3000);    // upstream calls per day, parallel/hedge calls included
const PARALLEL = Math.min(Math.max(Number(env.PLAYCHAT_PARALLEL || 2), 1), 3);
const HEDGE_MS = Number(env.PLAYCHAT_HEDGE_MS || 1500);      // one extra call if nothing arrived by then
const PER_MINUTE = Number(env.PLAYCHAT_PER_MINUTE || 30);
const MAX_INFLIGHT = Number(env.PLAYCHAT_MAX_INFLIGHT || 3);   // client messages, not upstream calls
const LOG_DIR = env.PLAYCHAT_LOG_DIR || '';
const LOG_LIMIT = 20 * 1024 * 1024;
const UPSTREAM_TIMEOUT = 8000;

if (!KEY || !TOKENS.length) {
  console.error('relay: MINIMAX_API_KEY and PLAYCHAT_TOKENS are required');
  process.exit(2);
}
const rows = glossary();

let day = '', usedToday = 0, inflight = 0, calmUntil = 0;   // calm: after an upstream 429, one call per message
const minute = new Map();
function today() { return new Date(Date.now() + 8 * 3600e3).toISOString().slice(0, 10); } // BJT day
function spend() {
  const d = today();
  if (d !== day) { day = d; usedToday = 0; }
  if (usedToday >= DAILY_CAP) return false;
  usedToday++;
  return true;
}

function authorized(header) {
  const m = /^Bearer (\S+)$/.exec(header || '');
  if (!m) return null;
  const got = Buffer.from(m[1]);
  for (const t of TOKENS) {
    const want = Buffer.from(t);
    if (want.length === got.length && crypto.timingSafeEqual(want, got)) return t.slice(0, 6);
  }
  return null;
}

function allowRate(id) {
  const now = Date.now();
  const list = (minute.get(id) || []).filter(t => now - t < 60e3);
  if (list.length >= PER_MINUTE) { minute.set(id, list); return false; }
  list.push(now);
  minute.set(id, list);
  return true;
}

function writeLog(record) {
  if (!LOG_DIR) return;
  try {
    const file = path.join(LOG_DIR, 'cloud-translations.jsonl');
    try { if (fs.statSync(file).size > LOG_LIMIT) fs.renameSync(file, file + '.' + Date.now()); } catch {}
    fs.appendFileSync(file, JSON.stringify(record) + '\n', { mode: 0o600 });
  } catch {}
}

// First good answer wins. PARALLEL identical calls start at once (upstream latency is mostly queueing noise),
// one more joins if nothing arrived after HEDGE_MS, and early failures are retried while calls remain.
function translateHedged(text, hints = null) {
  return new Promise((resolve, reject) => {
    let done = false, pending = 0, launched = 0, lastError = null, timer = null;
    const calm = Date.now() < calmUntil;
    const maxCalls = calm ? 1 : PARALLEL + 1;
    const finish = (fn, v) => { if (done) return; done = true; clearTimeout(timer); fn(v); };
    const launch = () => {
      if (launched > 0 && usedToday >= DAILY_CAP * 0.7) return false;   // near the cap: no extra calls
      if (!spend()) { lastError = new Error('daily cap'); return false; }
      launched++; pending++;
      translateCloud(text, { key: KEY, model: MODEL, rows, hints, timeoutMs: UPSTREAM_TIMEOUT, endpoint: UPSTREAM }).then(r => {
        pending--; finish(resolve, { ...r, calls: launched });
      }, e => {
        pending--; lastError = e;
        if (/upstream 429/.test(e.message)) calmUntil = Date.now() + 60e3;
        if (done || pending) return;
        if (Date.now() < calmUntil) return finish(reject, e);
        if (launched < maxCalls && launch()) return;
        finish(reject, e);
      });
      return true;
    };
    for (let i = 0; i < (calm ? 1 : PARALLEL); i++) launch();
    if (!launched) return finish(reject, lastError || new Error('daily cap'));
    timer = setTimeout(() => { if (!done && launched < maxCalls) launch(); }, HEDGE_MS);
  });
}

function send(res, status, obj) {
  const body = JSON.stringify(obj);
  res.writeHead(status, { 'Content-Type': 'application/json; charset=utf-8', 'Content-Length': Buffer.byteLength(body), 'Cache-Control': 'no-store' });
  res.end(body);
}

const server = http.createServer((req, res) => {
  const url = (req.url || '').split('?')[0];
  if (req.method === 'GET' && (url === '/playchat/healthz' || url === '/healthz')) return send(res, 200, { ok: true });
  if (req.method !== 'POST' || url !== '/playchat/v1/translate') return send(res, 404, { error: 'not found' });
  const who = authorized(req.headers.authorization);
  if (!who) return send(res, 401, { error: 'unauthorized' });
  const chunks = [];
  let size = 0;
  req.on('data', c => { size += c.length; if (size > 8192) req.destroy(); else chunks.push(c); });
  req.on('end', async () => {
    let body;
    try { body = JSON.parse(Buffer.concat(chunks).toString('utf8')); } catch { return send(res, 400, { error: 'bad json' }); }
    const text = typeof body.text === 'string' ? body.text.replace(/\s+/g, ' ').trim() : '';
    if (!text || [...text].length > 300) return send(res, 400, { error: 'bad text' });
    if (!allowRate(who)) return send(res, 429, { error: 'rate' });
    if (inflight >= MAX_INFLIGHT) return send(res, 503, { error: 'busy' });
    inflight++;
    const started = Date.now();
    try {
      const r = await translateHedged(text, sanitizeHints(body.hints));
      const ms = Date.now() - started;
      send(res, 200, { en: r.en, ms, calls: r.calls });
      console.log(`ok ${ms}ms calls=${r.calls} used=${usedToday}`);
      if (body.log === 1) writeLog({ t: new Date().toISOString(), zh: text, en: r.en, ms, model: r.model, calls: r.calls, v: String(body.v || '').slice(0, 32) });
    } catch (e) {
      console.log(`fail ${Date.now() - started}ms ${String(e.message).slice(0, 120)} used=${usedToday}`);
      send(res, e.message === 'daily cap' ? 429 : 502, { error: 'upstream' });
    } finally {
      inflight--;
    }
  });
});
server.keepAliveTimeout = 65e3;
server.headersTimeout = 70e3;
server.listen(PORT, '127.0.0.1', () => console.log(`playchat relay on 127.0.0.1:${PORT}, tokens=${TOKENS.length}, cap=${DAILY_CAP}/day`));
for (const sig of ['SIGTERM', 'SIGINT']) process.on(sig, () => server.close(() => process.exit(0)));
