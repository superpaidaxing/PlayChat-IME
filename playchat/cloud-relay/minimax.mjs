// Cloud translation core: Dota prompt + per-message glossary + MiniMax call + output cleanup.
// Shared by relay.mjs (production) and the offline evaluation scripts.
import fs from 'node:fs';
import https from 'node:https';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));

export const SYSTEM_PROMPT = [
  'You translate Chinese Dota 2 team chat into the short, natural English that players type on SEA servers.',
  'Reply with the English line only: no quotes, no notes, no Chinese.',
  'Translate every part of the message; never drop a clause. Keep all numbers and negations.',
  'Use common Dota shorthand (ult, tp, rosh, gank, pos 1, low hp, buyback, ward, push, def, bkb, blink) and short hero names.',
  'Keep it casual and brief like real chat. Do not over-think; answer at once.',
].join(' ');

function loadGlossary(dir) {
  const rows = [];
  try {
    const json = JSON.parse(fs.readFileSync(path.join(dir, 'dota_terms.json'), 'utf8'));
    for (const [zh, en] of json.terms || []) rows.push([zh, en]);
  } catch {}
  try {
    for (const line of fs.readFileSync(path.join(dir, 'dota_slang.tsv'), 'utf8').split('\n')) {
      if (!line.trim() || line.startsWith('#')) continue;
      const [zh, en] = line.split('\t');
      if (zh && en) rows.push([zh.trim(), en.trim()]);
    }
  } catch {}
  // Longest first so 大魔棒 wins over 魔棒.
  return rows.filter(([zh]) => [...zh].length >= 2).sort((a, b) => [...b[0]].length - [...a[0]].length);
}

let glossaryCache = null;
export function glossary(dir = here) {
  if (!glossaryCache || glossaryCache.dir !== dir) glossaryCache = { dir, rows: loadGlossary(dir) };
  return glossaryCache.rows;
}

// Terms of this message only (keeps the prompt short and cache-friendly).
export function glossaryHints(text, rows = glossary()) {
  const hits = [];
  let rest = text;
  for (const [zh, en] of rows) {
    if (hits.length >= 12) break;
    if (rest.includes(zh)) { hits.push(`${zh}=${en}`); rest = rest.split(zh).join('\u0000'); }
  }
  return hits;
}

// Client hints ("中文=English", from the IME's own lexicon incl. typo matches) replace the relay glossary when sent.
export function sanitizeHints(list) {
  if (!Array.isArray(list)) return null;
  const out = [];
  for (const h of list.slice(0, 16)) {
    if (typeof h !== 'string' || h.length > 60) continue;
    const at = h.indexOf('=');
    const zh = h.slice(0, at).trim(), en = h.slice(at + 1).trim();
    if (at < 1 || !zh || !en || /[\p{Script=Han}\n;()]/u.test(en) || /[\n;=()]/.test(zh)) continue;
    out.push(`${zh}=${en}`);
  }
  return out;
}

export function buildMessages(text, rows, clientHints = null) {
  const hints = clientHints ?? glossaryHints(text, rows);
  const user = hints.length ? `${text}\n(glossary: ${hints.join('; ')})` : text;
  return [{ role: 'system', content: SYSTEM_PROMPT }, { role: 'user', content: user }];
}

export function cleanOutput(raw) {
  let text = String(raw || '').replace(/<think>[\s\S]*?<\/think>/g, '').replace(/<think>[\s\S]*$/, '');
  text = text.split('\n').map(s => s.trim()).filter(Boolean)[0] || '';
  text = text.replace(/^(?:english|translation)\s*:\s*/i, '').replace(/^["'“”‘’`]+|["'“”‘’`]+$/g, '').trim();
  text = text.replace(/[\u2018\u2019]/g, "'").replace(/[\u201c\u201d]/g, '"').replace(/\s+/g, ' ');
  if (/[^.]\.$/.test(text)) text = text.slice(0, -1);
  if (!text || text.length > 400 || /\p{Script=Han}/u.test(text) || /[\x00-\x08\x0b\x0c\x0e-\x1f\x7f]/.test(text)) return '';
  return text;
}

export const DEFAULT_MODEL = 'MiniMax-M3.1-Flash';
export const ENDPOINT = 'https://api.minimaxi.com/v1/chat/completions';

const upstreamAgent = new https.Agent({ keepAlive: true, maxSockets: 8 });

// Minimal JSON POST over node:https (works on Node 16, which has no global fetch).
export function postJson(url, payload, { headers = {}, timeoutMs = 6000, agent = upstreamAgent, ca } = {}) {
  return new Promise((resolve, reject) => {
    const body = Buffer.from(JSON.stringify(payload));
    const req = https.request(url, {
      method: 'POST', agent, ca,
      headers: { 'Content-Type': 'application/json', 'Content-Length': body.length, ...headers },
    }, res => {
      const chunks = [];
      let size = 0;
      res.on('data', c => { size += c.length; if (size > 1 << 20) req.destroy(new Error('response too large')); else chunks.push(c); });
      res.on('end', () => {
        let json = {};
        try { json = JSON.parse(Buffer.concat(chunks).toString('utf8')); } catch {}
        resolve({ status: res.statusCode, json });
      });
      res.on('error', reject);
    });
    const timer = setTimeout(() => req.destroy(new Error('timeout')), timeoutMs);
    req.on('close', () => clearTimeout(timer));
    req.on('error', reject);
    req.end(body);
  });
}

// Returns {en, model, ms, usage}. Throws on HTTP/network errors or unusable output.
export async function translateCloud(text, { key, model = DEFAULT_MODEL, timeoutMs = 6000, rows, hints = null, endpoint = ENDPOINT } = {}) {
  if (!key) throw new Error('missing key');
  const started = Date.now();
  const { status, json: body } = await postJson(endpoint,
    { model, messages: buildMessages(text, rows, hints), max_tokens: 400, temperature: 0.2, reasoning_effort: 'minimal' },
    { headers: { Authorization: `Bearer ${key}` }, timeoutMs });
  if (status !== 200) throw new Error(`upstream ${status} ${body?.error?.message || ''}`.trim());
  if (body?.base_resp?.status_code) throw new Error(`upstream ${body.base_resp.status_code} ${body.base_resp.status_msg || ''}`);
  const en = cleanOutput(body?.choices?.[0]?.message?.content);
  if (!en) throw new Error('unusable output');
  return { en, model, ms: Date.now() - started, usage: body.usage };
}
