import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import fs from 'node:fs';
import http from 'node:http';
import https from 'node:https';
import readline from 'node:readline';
import test from 'node:test';
import { fileURLToPath } from 'node:url';

const fixture = name => fileURLToPath(new URL(`./fixtures/${name}`, import.meta.url));
const TOKEN = 'relaytest-0123456789abcdef0123';

// Fake MiniMax: plan[i] = [delayMs, status] for the i-th upstream call.
async function upstream(t, plan) {
  let calls = 0;
  const s = https.createServer({ key: fs.readFileSync(fixture('cloud_test.key')), cert: fs.readFileSync(fixture('cloud_test.crt')) }, (req, res) => {
    req.resume();
    const [delay, status] = plan[Math.min(calls, plan.length - 1)];
    const n = ++calls;
    setTimeout(() => {
      res.writeHead(status, { 'Content-Type': 'application/json' });
      res.end(JSON.stringify(status === 200 ? { choices: [{ message: { content: `<think>x</think>\nanswer ${n}.` } }] } : { error: { message: 'boom' } }));
    }, delay);
  });
  await new Promise(r => s.listen(0, '127.0.0.1', r));
  t.after(() => { s.closeAllConnections?.(); s.close(); });
  return { url: `https://127.0.0.1:${s.address().port}/v1/chat/completions`, calls: () => calls };
}

async function relay(t, upstreamUrl, extra = {}) {
  const port = 20000 + Math.floor(Math.random() * 20000);
  const child = spawn(process.execPath, [fileURLToPath(new URL('../cloud-relay/relay.mjs', import.meta.url))], {
    env: { PATH: process.env.PATH, MINIMAX_API_KEY: 'k', PLAYCHAT_TOKENS: TOKEN, PLAYCHAT_PORT: String(port),
      PLAYCHAT_UPSTREAM: upstreamUrl, NODE_EXTRA_CA_CERTS: fixture('cloud_test.crt'), PLAYCHAT_HEDGE_MS: '300', ...extra },
  });
  t.after(() => child.kill());
  const lines = readline.createInterface({ input: child.stdout })[Symbol.asyncIterator]();
  assert.match((await lines.next()).value, /relay on/);
  return port;
}

function post(port, body, token = TOKEN) {
  return new Promise((resolve, reject) => {
    const data = JSON.stringify(body);
    const req = http.request({ host: '127.0.0.1', port, method: 'POST', path: '/playchat/v1/translate',
      headers: { Authorization: `Bearer ${token}`, 'Content-Type': 'application/json' } }, res => {
      const c = []; res.on('data', d => c.push(d)); res.on('end', () => resolve({ status: res.statusCode, json: JSON.parse(Buffer.concat(c)) }));
    });
    req.on('error', reject); req.end(data);
  });
}

test('two parallel calls: the fast one wins', async t => {
  const up = await upstream(t, [[1500, 200], [50, 200]]);
  const port = await relay(t, up.url);
  const started = Date.now();
  const r = await post(port, { text: '我没大你们先别开等我十秒' });
  assert.equal(r.status, 200);
  assert.equal(r.json.en, 'answer 2');
  assert.ok(Date.now() - started < 1000);
  assert.equal(r.json.calls, 2);
});

test('hedge call joins when both first calls are slow', async t => {
  const up = await upstream(t, [[3000, 200], [3000, 200], [50, 200]]);
  const port = await relay(t, up.url);
  const r = await post(port, { text: '我没大你们先别开等我十秒' });
  assert.equal(r.json.en, 'answer 3');
  assert.equal(up.calls(), 3);
});

test('failures are retried once, then reported; bad token and bad text rejected', async t => {
  const up = await upstream(t, [[10, 500], [10, 500], [10, 200]]);
  const port = await relay(t, up.url);
  assert.equal((await post(port, { text: '好的我知道了你们先走' })).json.en, 'answer 3');
  const down = await upstream(t, [[10, 500]]);
  const port2 = await relay(t, down.url);
  assert.equal((await post(port2, { text: '好的我知道了你们先走' })).status, 502);
  assert.equal(down.calls(), 3);
  assert.equal((await post(port2, { text: 'x' }, 'wrong-token-0123456789abcdef')).status, 401);
  assert.equal((await post(port2, { text: '' })).status, 400);
});

test('daily cap stops upstream calls', async t => {
  const up = await upstream(t, [[10, 200]]);
  const port = await relay(t, up.url, { PLAYCHAT_DAILY_CAP: '2', PLAYCHAT_PARALLEL: '1' });
  assert.equal((await post(port, { text: '好的我知道了你们先走' })).status, 200);
  assert.equal((await post(port, { text: '好的我知道了你们先走' })).status, 200);
  assert.equal((await post(port, { text: '好的我知道了你们先走' })).status, 429);
  assert.equal(up.calls(), 2);
});

test('client lexicon hints replace the relay glossary, after sanitizing', async () => {
  const { buildMessages, sanitizeHints } = await import('../cloud-relay/minimax.mjs');
  assert.deepEqual(sanitizeHints(['天伙=Sun Strike', 'A帐=Aghs', 'bad', '中=文', 'x=a;b', 7, 'z'.repeat(70)]),
    ['天伙=Sun Strike', 'A帐=Aghs']);
  assert.equal(sanitizeHints('nope'), null);
  const user = buildMessages('卡尔天伙没中', [['卡尔', 'Invoker']], ['天伙=Sun Strike'])[1].content;
  assert.equal(user, '卡尔天伙没中\n(glossary: 天伙=Sun Strike)');
  assert.equal(buildMessages('卡尔天伙没中', [['卡尔', 'Invoker']])[1].content, '卡尔天伙没中\n(glossary: 卡尔=Invoker)');
});
