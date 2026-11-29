import assert from 'node:assert/strict';
import fs from 'node:fs';
import { copyFile, mkdir, mkdtemp, rm, symlink, writeFile } from 'node:fs/promises';
import os from 'node:os';
import path from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';
import test from 'node:test';

const app = fileURLToPath(new URL('../../../app/', import.meta.url));
const source = '我没大招，先别打肉山。';

async function stage(t, vocab) {
  const folder = await mkdtemp(path.join(os.tmpdir(), 'playchat-loader-'));
  t.after(() => rm(folder, { recursive: true, force: true }));
  for (const name of ['translation.mjs', 'protocol.mjs']) {
    await copyFile(new URL('../translator/' + name, import.meta.url), path.join(folder, name));
  }
  await symlink(path.join(app, 'engine'), path.join(folder, 'engine'), 'dir');
  const model = path.join(folder, 'model');
  await mkdir(model);
  const weights = 'model.zhen.intgemm.alphas.bin';
  await symlink(path.join(app, 'model', weights), path.join(model, weights));
  if (vocab === undefined) {
    await symlink(path.join(app, 'model', 'vocab.zhen.spm'), path.join(model, 'vocab.zhen.spm'));
  } else {
    await writeFile(path.join(model, 'vocab.zhen.spm'), vocab);
  }
  return import(pathToFileURL(path.join(folder, 'translation.mjs')).href);
}

test('loads real pinned weights in partial reads without an intermediate full model buffer', async t => {
  const { createTranslator } = await stage(t);
  const readFile = fs.readFileSync;
  t.mock.method(fs, 'readFileSync', (name, options) => {
    assert.doesNotMatch(String(name), /[\\/]model[\\/]/, 'model asset used a whole-file Buffer');
    return readFile(name, options);
  });
  const read = fs.readSync;
  t.mock.method(fs, 'readSync', (fd, buffer, offset, length, position) => {
    assert.ok(ArrayBuffer.isView(buffer));
    return read(fd, buffer, offset, Math.min(length, 64 * 1024), position);
  });
  const translate = await createTranslator();
  assert.equal(translate(source), "I don't have ult, don't take Roshan yet");
  assert.ok(fs.readSync.mock.callCount() > 100);
});

test('rejects a truncated vocabulary before constructing the decoder', async t => {
  const { createTranslator } = await stage(t, Buffer.from([0]));
  await assert.rejects(createTranslator, /模型文件校验失败.*vocab\.zhen\.spm/);
});

test('rejects an unexpected EOF after a valid initial size check', async t => {
  const { createTranslator } = await stage(t);
  const read = fs.readSync;
  t.mock.method(fs, 'readSync', (fd, buffer, offset, length, position) => {
    if (ArrayBuffer.isView(buffer) && buffer.byteLength === 43_977_788) return 0;
    return read(fd, buffer, offset, length, position);
  });
  await assert.rejects(createTranslator, /模型文件校验失败.*model\.zhen\.intgemm/);
});

test('rejects a same-length vocabulary with invalid contents', async t => {
  const vocab = fs.readFileSync(path.join(app, 'model', 'vocab.zhen.spm'));
  vocab[0] ^= 1;
  const { createTranslator } = await stage(t, vocab);
  await assert.rejects(createTranslator, /模型文件校验失败.*vocab\.zhen\.spm/);
});
