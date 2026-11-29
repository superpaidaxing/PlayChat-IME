import { existsSync, writeFileSync } from 'node:fs';
import { createInterface } from 'node:readline';
import { setTimeout } from 'node:timers/promises';

console.log('READY\t1');
for await (const line of createInterface({ input: process.stdin })) {
  const [, id, source] = line.split('\t');
  if (id === '1') {
    writeFileSync(new URL('./slow-request-started', import.meta.url), '');
    if (existsSync(new URL('./release-mode', import.meta.url))) {
      while (!existsSync(new URL('./old-request-can-finish', import.meta.url))) await setTimeout(5);
      console.log(['RESULT', id, source, Buffer.from('Old response.').toString('hex')].join('\t'));
      writeFileSync(new URL('./old-response-written', import.meta.url), '');
    }
    continue;
  }
  const english = Buffer.from("Wait for me. Don't engage yet.").toString('hex');
  console.log(['RESULT', id, source, english].join('\t'));
}
