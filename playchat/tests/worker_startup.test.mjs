import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import { once } from 'node:events';
import { copyFile, mkdtemp, rm, writeFile } from 'node:fs/promises';
import os from 'node:os';
import path from 'node:path';
import readline from 'node:readline';
import test from 'node:test';

const period = { timeout: 8000 };
const source = '先走，我断后';
const request = `TRANSLATE\t7\t${Buffer.from(source).toString('hex')}\n`;
const result = `RESULT\t7\t${Buffer.from(source).toString('hex')}\t${Buffer.from('Go.').toString('hex')}`;

async function openWorker(t, prewarm = true) {
  const temp = await mkdtemp(path.join(os.tmpdir(), 'playchat-worker-'));
  await copyFile(new URL('./fixtures/first_request_worker.mjs', import.meta.url), path.join(temp, 'worker.mjs'));
  await copyFile(new URL('../translator/protocol.mjs', import.meta.url), path.join(temp, 'protocol.mjs'));
  await writeFile(path.join(temp, 'translation.mjs'), `
    export async function createTranslator() {
      return source => {
        process.stderr.write(source + '\\n');
        return 'Go.';
      };
    }
  `);
  const child = spawn(process.execPath, [path.join(temp, 'worker.mjs'), ...(prewarm ? ['--prewarm'] : [])]);
  const closed = once(child, 'close');
  const replies = readline.createInterface({ input: child.stdout })[Symbol.asyncIterator]();
  const decodes = readline.createInterface({ input: child.stderr })[Symbol.asyncIterator]();
  t.after(async () => {
    child.stdin.end();
    child.kill();
    await closed;
    await rm(temp, { force: true, recursive: true });
  });
  const next = async iterator => {
    const row = await iterator.next();
    assert.equal(row.done, false);
    return row.value;
  };
  return {
    child, reply: () => next(replies), decode: () => next(decodes),
    allDecodes: async () => {
      const remaining = [];
      for (let entry = await decodes.next(); !entry.done; entry = await decodes.next()) {
        remaining.push(entry.value);
      }
      assert.deepEqual(await closed, [0, null]);
      return remaining;
    },
  };
}

test('a request dispatched on READY becomes the first decode', period, async t => {
  const worker = await openWorker(t);
  assert.equal(await worker.reply(), 'READY\t1');
  worker.child.stdin.end(request);
  assert.equal(await worker.reply(), result);
  assert.deepEqual(await worker.allDecodes(), [source]);
});

test('a worker with no request still warms before the next reply', period, async t => {
  const worker = await openWorker(t);
  assert.equal(await worker.reply(), 'READY\t1');
  assert.equal(await worker.decode(), '你好。');
  worker.child.stdin.end(request);
  assert.equal(await worker.reply(), result);
  assert.deepEqual(await worker.allDecodes(), [source]);
});

test('closing stdin before any request skips speculative decode', period, async t => {
  const worker = await openWorker(t);
  worker.child.stdin.end();
  assert.equal(await worker.reply(), 'READY\t1');
  assert.deepEqual(await worker.allDecodes(), []);
});

for (const prewarm of [false, true]) {
  test(`protocol errors permit a subsequent real request with prewarm=${prewarm}`, period, async t => {
    const worker = await openWorker(t, prewarm);
    worker.child.stdin.end('TRANSLATE\t6\tzz\n' + request);
    assert.equal(await worker.reply(), 'READY\t1');
    assert.match(await worker.reply(), /^ERROR\t6\t[0-9a-f]+$/);
    assert.equal(await worker.reply(), result);
    assert.deepEqual(await worker.allDecodes(), [source]);
  });
}
