import readline from 'node:readline';
import { createTranslator } from './translation.mjs';
import { parseRequest, encode } from './protocol.mjs';

const firstRequestWindowMs = 150;
let lines;
try {
  const translate=await createTranslator();
  lines = readline.createInterface({input: process.stdin, crlfDelay: Infinity});
  const input = lines[Symbol.asyncIterator]();
  const first = input.next();
  process.stdout.write('READY\t1\n');
  if (process.argv.includes('--prewarm')) {
    // The host can dispatch a queued translation as soon as it receives READY.
    let timer;
    try {
      const idle = new Promise(resolve => { timer = setTimeout(resolve, firstRequestWindowMs, true); });
      if (await Promise.race([first.then(() => false), idle])) translate('你好。');
    } finally {
      clearTimeout(timer);
    }
  }
  for (let entry = await first; !entry.done; entry = await input.next()) {
    const line = entry.value;
    const candidate=line.split('\t',2)[1] || '';
    const id=/^[1-9][0-9]{0,8}$/.test(candidate)?candidate:'0';
    try {
      const request=parseRequest(line);
      const output=translate(request.source);
      process.stdout.write(`RESULT\t${request.id}\t${encode(request.source)}\t${encode(output)}\n`);
    } catch (error) {
      process.stdout.write(`ERROR\t${id}\t${encode(error.message || String(error))}\n`);
    }
  }
} catch(error) {
  process.stdout.write(`FATAL\t${encode(error.message || String(error))}\n`);
  process.exitCode=1;
} finally {
  lines?.close();
}
