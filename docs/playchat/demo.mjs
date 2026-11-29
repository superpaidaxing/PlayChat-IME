// Usage: node demo.mjs <install dir>/translator/worker.mjs "句子1" "句子2" ...  (set DEMO_DATA to an empty folder)
// Feed sentences to the real packaged worker over its stdin protocol and print what the IME would commit.
import { spawn } from 'node:child_process';
import readline from 'node:readline';
const worker = process.argv[2];
const sentences = process.argv.slice(3);
const hex = s => Buffer.from(s, 'utf8').toString('hex');
const unhex = h => Buffer.from(h, 'hex').toString('utf8');
const child = spawn(process.execPath, [worker, '--prewarm'], { env: { ...process.env, PLAYCHAT_IME_DATA_DIR: process.env.DEMO_DATA } });
const rl = readline.createInterface({ input: child.stdout });
let pending = null, t0 = 0;
const t = Date.now();
rl.on('line', line => {
  const f = line.split('\t');
  if (f[0] === 'READY') { console.log(`worker READY (${Date.now() - t} ms, offline model loaded)\n`); next(); }
  else if (f[0] === 'RESULT') { const ms = Date.now() - t0; console.log(`${String(ms).padStart(4)} ms  ${unhex(f[2])}\n         → ${unhex(f[3])}`); next(); }
  else console.log(line);
});
let i = 0;
function next() {
  if (i >= sentences.length) { child.stdin.end(); return; }
  t0 = Date.now(); child.stdin.write(`TRANSLATE\t${i + 1}\t${hex(sentences[i++])}\n`);
}
