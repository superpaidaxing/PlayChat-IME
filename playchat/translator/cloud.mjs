// Optional cloud enhancement for long messages. The local translation always runs too and is used whenever the
// cloud is off, unreachable, slow (over budget) or returns something unusable. Offline play is never blocked.
import fs from 'node:fs';
import https from 'node:https';
import path from 'node:path';
import { ensureQuestion, normalizeNumbers, numbersPreserved } from './chat_pipeline.mjs';
import { cleanTranslation } from './protocol.mjs';

const DEFAULTS = { enabled: true, endpoint: '', token: '', ca: '', budgetMs: 2500, connectMs: 800, minHan: 8 };
const NETWORK_CODES = new Set(['ECONNREFUSED', 'ENOTFOUND', 'EAI_AGAIN', 'ENETUNREACH', 'EHOSTUNREACH', 'ECONNRESET',
  'EPIPE', 'ETIMEDOUT', 'ECONNABORTED', 'CONNECT_TIMEOUT', 'DEPTH_ZERO_SELF_SIGNED_CERT', 'SELF_SIGNED_CERT_IN_CHAIN',
  'UNABLE_TO_VERIFY_LEAF_SIGNATURE', 'ERR_TLS_CERT_ALTNAME_INVALID', 'CERT_HAS_EXPIRED', 'EPROTO']);

function readJson(file) { try { return JSON.parse(fs.readFileSync(file, 'utf8')); } catch { return null; } }

export function hanCount(text) { return (String(text).match(/\p{Script=Han}/gu) || []).length; }

// root: folder with the shipped cloud.json; data: per-user data folder (switch files, overrides, breaker state).
export function createCloud({ root, data, version = '', now = () => Date.now() } = {}) {
  const shipped = readJson(path.join(root, 'cloud.json')) || {};
  const agent = new https.Agent({ keepAlive: true, maxSockets: 4, keepAliveMsecs: 20e3 });
  const stateFile = data ? path.join(data, 'cloud-state.json') : null;
  let state = (stateFile && readJson(stateFile)) || { until: 0, fails: 0 };

  function config() {
    const local = (data && readJson(path.join(data, 'cloud.json'))) || {};
    const c = { ...DEFAULTS, ...shipped };
    // Players may only tune timing locally; endpoint, token and certificate come from the installer.
    for (const k of ['budgetMs', 'minHan']) if (Number.isFinite(local[k])) c[k] = local[k];
    c.budgetMs = Math.min(Math.max(c.budgetMs, 500), 6000);
    if (data && fs.existsSync(path.join(data, 'cloud-off'))) c.enabled = false;
    c.log = !!(data && fs.existsSync(path.join(data, 'translation-log.on')));
    return c;
  }
  function save() { if (stateFile) try { fs.writeFileSync(stateFile, JSON.stringify(state)); } catch {} }
  function trip() {
    state = { fails: state.fails + 1, until: now() + Math.min(30e3 * 2 ** state.fails, 10 * 60e3) };
    save();
  }
  function healthy() {
    if (state.fails) { state = { until: 0, fails: 0 }; save(); }
  }
  function usable(c) { return c.enabled && c.endpoint && c.token && c.ca && now() >= state.until; }

  function request(c, method, url, payload, timeoutMs) {
    let req;
    let flushedResolve;
    const flushed = new Promise(r => { flushedResolve = r; });
    const result = new Promise((resolve, reject) => {
      const body = payload ? Buffer.from(JSON.stringify(payload)) : null;
      req = https.request(url, {
        method, agent, ca: c.ca,
        headers: { Authorization: `Bearer ${c.token}`, ...(body ? { 'Content-Type': 'application/json', 'Content-Length': body.length } : {}) },
      }, res => {
        const chunks = [];
        res.on('data', d => { if (chunks.length < 64) chunks.push(d); });
        res.on('end', () => {
          let json = {};
          try { json = JSON.parse(Buffer.concat(chunks).toString('utf8')); } catch {}
          resolve({ status: res.statusCode, json });
        });
        res.on('error', reject);
      });
      let connected = false;
      req.on('socket', socket => {
        const mark = () => { connected = true; };
        if (!socket.connecting) mark(); else socket.once('secureConnect', mark);
      });
      // The local decoder blocks the event loop, so a late timer may only mean "this PC was busy", not
      // "network down". When the timer fired late, give the handshake one more window before declaring failure.
      let connectTimer;
      const armConnect = (graceLeft) => {
        const due = Date.now() + c.connectMs;
        connectTimer = setTimeout(() => {
          if (connected) return;
          if (graceLeft && Date.now() - due > 100) return armConnect(graceLeft - 1);
          const e = new Error('connect timeout'); e.code = 'CONNECT_TIMEOUT'; req.destroy(e);
        }, c.connectMs);
      };
      armConnect(2);
      const totalTimer = setTimeout(() => req.destroy(Object.assign(new Error('slow'), { code: 'SLOW' })), timeoutMs);
      req.on('finish', () => flushedResolve());
      req.on('close', () => { clearTimeout(connectTimer); clearTimeout(totalTimer); flushedResolve(); });
      req.on('error', reject);
      req.end(body || undefined);
    });
    return { result, flushed, abort: () => req.destroy(Object.assign(new Error('aborted'), { code: 'ABORTED' })) };
  }

  function classify(error) {
    if (NETWORK_CODES.has(error?.code)) trip();
  }

  return {
    config,
    state: () => ({ ...state }),
    eligible(source) {
      const c = config();
      return usable(c) && hanCount(source) >= c.minHan;
    },
    // Opens the TLS connection early (first keystroke) so Enter does not pay for the handshake.
    warm() {
      const c = config();
      if (!usable(c)) return Promise.resolve(false);
      const url = c.endpoint.replace(/\/v1\/translate$/, '/healthz');
      const r = request(c, 'GET', url, null, 3000);
      return r.result.then(res => { if (res.status === 200) healthy(); return res.status === 200; },
        e => { classify(e); return false; });
    },
    // Returns {flushed, result: Promise<string|null>, abort}. Never rejects.
    start(source, hints = []) {
      const c = config();
      const started = now();
      const payload = { text: source, v: version, log: c.log ? 1 : 0, ...(hints.length ? { hints } : {}) };
      const r = request(c, 'POST', c.endpoint, payload, c.budgetMs + 200);
      const result = r.result.then(res => {
        healthy();
        const en = typeof res.json?.en === 'string' ? res.json.en.trim() : '';
        return res.status === 200 && en ? en : null;
      }, e => { classify(e); return null; });
      return { flushed: r.flushed, result, abort: r.abort, deadline: started + c.budgetMs };
    },
  };
}

const sleep = ms => new Promise(resolve => { const t = setTimeout(resolve, Math.max(0, ms)); t.unref?.(); });

// Long messages: cloud and local run side by side; the cloud answer is used only if it arrives within budget.
// pipeline(source) is the synchronous local translator; phraseHit skips the cloud for phrasebook lines.
// hints: "中文=English" glossary lines for this message (the worker's lexicon, typos included) for the prompt.
export async function translateWithCloud(cloud, pipeline, source, phraseHit = false, hints = []) {
  if (phraseHit || !cloud.eligible(source)) return pipeline(source);
  const job = cloud.start(source, hints);
  await Promise.race([job.flushed, sleep(400)]);   // get the request onto the wire before the CPU-bound local decode
  const local = pipeline(source);
  const english = await Promise.race([job.result, sleep(job.deadline - Date.now()).then(() => undefined)]);
  // Over budget: answer with the local line now. The late reply is simply dropped (not aborted), so the
  // keep-alive connection survives for the next message instead of paying a new TLS handshake.
  if (english === undefined) return { ...local, route: local.route + '|cloud-slow' };
  if (english) {
    try {
      const checked = cleanTranslation(english);
      if (numbersPreserved(normalizeNumbers(source), checked))
        return { output: ensureQuestion(source, checked), route: 'cloud', attempts: local.attempts };
    } catch {}
  }
  return { ...local, route: local.route + '|cloud-fail' };
}
