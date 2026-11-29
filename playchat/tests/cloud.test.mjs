import assert from 'node:assert/strict';
import fs from 'node:fs';
import https from 'node:https';
import os from 'node:os';
import path from 'node:path';
import test from 'node:test';
import { createCloud, translateWithCloud } from '../translator/cloud.mjs';
import { tidyEnglish } from '../translator/chat_pipeline.mjs';

const fixture = name => fs.readFileSync(new URL(`./fixtures/${name}`, import.meta.url), 'utf8');
const LONG = '我没大你们先别开等我十秒钟再说';
const local = source => ({ output: 'local ' + source.length, route: 'model', attempts: 1 });

async function server(t, handler, cert = 'cloud_test') {
  const seen = [];
  const s = https.createServer({ key: fixture(cert + '.key'), cert: fixture(cert + '.crt') }, (req, res) => {
    const chunks = [];
    req.on('data', c => chunks.push(c));
    req.on('end', () => {
      const body = chunks.length ? JSON.parse(Buffer.concat(chunks).toString()) : null;
      seen.push({ url: req.url, auth: req.headers.authorization, body });
      handler(req, res, body);
    });
  });
  await new Promise(r => s.listen(0, '127.0.0.1', r));
  t.after(() => { s.closeAllConnections?.(); s.close(); });
  return { port: s.address().port, seen };
}

function setup(t, port, extra = {}) {
  const root = fs.mkdtempSync(path.join(os.tmpdir(), 'pc-cloud-root-'));
  const data = fs.mkdtempSync(path.join(os.tmpdir(), 'pc-cloud-data-'));
  t.after(() => { fs.rmSync(root, { recursive: true, force: true }); fs.rmSync(data, { recursive: true, force: true }); });
  fs.writeFileSync(path.join(root, 'cloud.json'), JSON.stringify({
    endpoint: `https://127.0.0.1:${port}/playchat/v1/translate`, token: 'tok-123456789012345678901234',
    ca: fixture('cloud_test.crt'), budgetMs: 800, connectMs: 300, ...extra,
  }));
  return { root, data, cloud: createCloud({ root, data, version: 'test' }) };
}

const reply = (res, status, obj, delay = 0) => setTimeout(() => {
  res.writeHead(status, { 'Content-Type': 'application/json' });
  res.end(JSON.stringify(obj));
}, delay);

test('cloud answer within budget replaces the local one', async t => {
  const { port, seen } = await server(t, (req, res) => reply(res, 200, { en: "No ult, don't go yet, wait 10s" }, 50));
  const { cloud } = setup(t, port);
  const r = await translateWithCloud(cloud, local, LONG);
  assert.equal(r.route, 'cloud');
  assert.equal(r.output, "No ult, don't go yet, wait 10s");
  assert.equal(seen[0].auth, 'Bearer tok-123456789012345678901234');
  assert.equal(seen[0].body.text, LONG);
  assert.equal(seen[0].body.log, 0);
  assert.equal(seen[0].body.hints, undefined);
});

test('lexicon hits travel to the relay as prompt hints', async t => {
  const { port, seen } = await server(t, (req, res) => reply(res, 200, { en: 'No ult, wait 10s for Aghs' }));
  const { cloud } = setup(t, port);
  const r = await translateWithCloud(cloud, local, LONG, false, ['天伙=Sun Strike', 'A帐=Aghs']);
  assert.equal(r.route, 'cloud');
  assert.deepEqual(seen[0].body.hints, ['天伙=Sun Strike', 'A帐=Aghs']);
});

test('slow cloud falls back to local at the budget', async t => {
  const { port } = await server(t, (req, res) => reply(res, 200, { en: 'late' }, 3000));
  const { cloud } = setup(t, port);
  const started = Date.now();
  const r = await translateWithCloud(cloud, local, LONG);
  const ms = Date.now() - started;
  assert.equal(r.route, 'model|cloud-slow');
  assert.ok(ms >= 700 && ms < 1500, `took ${ms} ms`);
  assert.equal(cloud.state().fails, 0, 'slowness alone must not open the breaker');
});

test('unreachable relay trips the breaker; later messages skip the cloud at once', async t => {
  const { port } = await server(t, () => {});
  const { cloud } = setup(t, 1); // port 1: connection refused
  const started = Date.now();
  const r = await translateWithCloud(cloud, local, LONG);
  assert.equal(r.route, 'model|cloud-fail');
  assert.ok(Date.now() - started < 600);
  assert.equal(cloud.state().fails, 1);
  assert.equal(cloud.eligible(LONG), false);
  const again = await translateWithCloud(cloud, local, LONG);
  assert.equal(again.route, 'model');
});

test('a relay with a different certificate is rejected', async t => {
  const { port } = await server(t, (req, res) => reply(res, 200, { en: 'evil' }), 'cloud_other');
  const { cloud } = setup(t, port);
  const r = await translateWithCloud(cloud, local, LONG);
  assert.equal(r.route, 'model|cloud-fail');
  assert.equal(cloud.state().fails, 1);
});

test('cloud-off switch, short messages and phrasebook hits stay local', async t => {
  const { port, seen } = await server(t, (req, res) => reply(res, 200, { en: 'cloud' }));
  const { cloud, data } = setup(t, port);
  assert.equal((await translateWithCloud(cloud, local, '等我十秒')).route, 'model');
  assert.equal((await translateWithCloud(cloud, local, LONG, true)).route, 'model');
  fs.writeFileSync(path.join(data, 'cloud-off'), '');
  assert.equal((await translateWithCloud(cloud, local, LONG)).route, 'model');
  assert.equal(seen.length, 0);
});

test('cloud output that loses a number or contains Chinese is not used', async t => {
  let answer = 'No ult, wait for me';
  const { port } = await server(t, (req, res) => reply(res, 200, { en: answer }));
  const { cloud } = setup(t, port);
  assert.equal((await translateWithCloud(cloud, local, LONG)).route, 'model|cloud-fail');
  answer = 'wait 10s 中文';
  assert.equal((await translateWithCloud(cloud, local, LONG)).route, 'model|cloud-fail');
});

test('translation log switch is forwarded; warm() hits healthz', async t => {
  const { port, seen } = await server(t, (req, res) => reply(res, 200, req.url.endsWith('healthz') ? { ok: true } : { en: 'wait 10s' }));
  const { cloud, data } = setup(t, port);
  assert.equal(await cloud.warm(), true);
  assert.equal(seen[0].url, '/playchat/healthz');
  fs.writeFileSync(path.join(data, 'translation-log.on'), '');
  await translateWithCloud(cloud, local, LONG);
  assert.equal(seen[1].body.log, 1);
});

test('tidyEnglish fixes Chinese punctuation and missing spaces', () => {
  assert.equal(tidyEnglish('tried this，I think so，ok。'), 'tried this, I think so, ok.');
  assert.equal(tidyEnglish('join the cloud.For as long'), 'join the cloud. For as long');
  assert.equal(tidyEnglish('They’re here'), "They're here");
  assert.equal(tidyEnglish('wait 1.5s, ok'), 'wait 1.5s, ok');
});

test('installer migration only flips an untouched default punctuation lock', async () => {
  const { migrate } = await import('../translator/migrate_config.mjs');
  const toml = '# 标点锁定\npunctuation_lock = "follow"\nvim_mode_apps = []\n';
  assert.equal(migrate(toml), '# 标点锁定\npunctuation_lock = "english"\nvim_mode_apps = []\n');
  assert.equal(migrate('punctuation_lock = "chinese"\n'), 'punctuation_lock = "chinese"\n');
});

test('a busy event loop during the handshake is not mistaken for a dead network', async t => {
  const { port } = await server(t, (req, res) => reply(res, 200, { en: "No ult, don't go yet, wait 10s" }, 50));
  const { cloud } = setup(t, port, { budgetMs: 3000, connectMs: 200 });
  const busy = source => { const end = Date.now() + 700; while (Date.now() < end); return local(source); };
  const r = await translateWithCloud(cloud, busy, LONG);
  assert.equal(r.route, 'cloud');
  assert.equal(cloud.state().fails, 0);
});
