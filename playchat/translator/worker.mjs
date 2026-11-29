import fs from 'node:fs';
import path from 'node:path';
import readline from 'node:readline';
import { fileURLToPath } from 'node:url';
import { createTranslator } from './translation.mjs';
import { parseRequest, encode } from './protocol.mjs';
import { compileTerms, createChatPipeline, parsePhrasebook, parseUserTerms, phraseKey, termHints, tidyEnglish } from './chat_pipeline.mjs';
import { createCloud, translateWithCloud } from './cloud.mjs';

const VERSION = '0.2.0-beta.11';

const root = path.dirname(fileURLToPath(import.meta.url));

// Same data directory the Server uses: explicit override first, then the installed per-user folder.
function dataDirectory() {
  const override = process.env.PLAYCHAT_IME_DATA_DIR;
  if (override && path.isAbsolute(override)) return override;
  const local = process.env.LOCALAPPDATA;
  if (!local) return null;
  const installed = path.join(local, 'PlayChatIME', 'data');
  return fs.existsSync(installed) ? installed : path.join(local, 'playchatime');
}

function readText(file) {
  try { return fs.readFileSync(file, 'utf8'); } catch { return ''; }
}

const data = dataDirectory();
const builtinPhrases = parsePhrasebook(readText(path.join(root, 'dota_phrases.tsv')));
const userPhraseFile = data ? path.join(data, 'playchat-phrases.tsv') : null;
let userPhrases = { mtime: -1, merged: builtinPhrases };
function phrasebook() {
  if (!userPhraseFile) return builtinPhrases;
  let mtime = 0;
  try { mtime = fs.statSync(userPhraseFile).mtimeMs; } catch { mtime = 0; }
  if (mtime !== userPhrases.mtime) {
    const merged = new Map(builtinPhrases);
    for (const [k, v] of parsePhrasebook(mtime ? readText(userPhraseFile) : '')) merged.set(k, v);
    userPhrases = { mtime, merged };
  }
  return userPhrases.merged;
}

// Opt-in local log: only when the player creates translation-log.on in the data folder. Never leaves the PC.
const LOG_LIMIT = 5 * 1024 * 1024;
function logTranslation(source, output, route, ms) {
  if (!data) return;
  try {
    if (!fs.existsSync(path.join(data, 'translation-log.on'))) return;
    const file = path.join(data, 'translation-log.jsonl');
    try { if (fs.statSync(file).size > LOG_LIMIT) fs.renameSync(file, file + '.1'); } catch {}
    fs.appendFileSync(file, JSON.stringify({ t: new Date().toISOString(), zh: source, en: output, route, ms }) + '\n');
  } catch {}
}

// Built-in lexicon (heroes, items, abilities, slang with priorities and pinyin) plus the player's own
// playchat-terms.tsv in the data folder (中文<TAB>English, highest priority), reloaded when the file changes.
let table = {};
try { table = JSON.parse(readText(path.join(root, 'dota_terms.json')) || '{}'); } catch { table = {}; }
const userTermFile = data ? path.join(data, 'playchat-terms.tsv') : null;
let lexicon = { mtime: -2, terms: [] };
function currentTerms() {
  let mtime = -1;
  if (userTermFile) try { mtime = fs.statSync(userTermFile).mtimeMs; } catch { mtime = -1; }
  if (mtime !== lexicon.mtime) {
    let terms = [];
    try { terms = compileTerms(table, mtime >= 0 ? parseUserTerms(readText(userTermFile)) : []); } catch { terms = []; }
    lexicon = { mtime, terms, pipeline: null };
  }
  return lexicon;
}

const cloud = createCloud({ root, data, version: VERSION });

try {
  const translateRaw = await createTranslator();
  const pipelineFor = lex => (lex.pipeline ||= createChatPipeline({ translateRaw, terms: lex.terms, phrasebook }));
  const recent = new Map();
  let lastLexicon = null;
  // Exercise the full decoder once so the real request can use warmed WASM code.
  // Local decode first (it blocks the event loop), then open the relay connection in the background.
  pipelineFor(currentTerms());   // compile the lexicon before READY, not on the first Enter
  if (process.argv.includes('--prewarm')) { translateRaw('你好。'); cloud.warm(); }
  process.stdout.write('READY\t1\n');
  const lines = readline.createInterface({ input: process.stdin, crlfDelay: Infinity });
  for await (const line of lines) {
    const candidate = line.split('\t', 2)[1] || '';
    const id = /^[1-9][0-9]{0,8}$/.test(candidate) ? candidate : '0';
    try {
      const request = parseRequest(line);
      const started = Date.now();
      const lex = currentTerms();
      if (lex !== lastLexicon) { recent.clear(); lastLexicon = lex; }   // player edited playchat-terms.tsv
      let result = recent.get(request.source);
      if (!result) {
        result = await translateWithCloud(cloud, pipelineFor(lex), request.source,
          phrasebook().has(phraseKey(request.source)), termHints(request.source, lex.terms));
        result = { ...result, output: tidyEnglish(result.output) };
        if (result.route !== 'phrasebook' && !result.route.includes('|cloud-')) {
          recent.set(request.source, result);
          if (recent.size > 256) recent.delete(recent.keys().next().value);
        }
      }
      process.stdout.write(`RESULT\t${request.id}\t${encode(request.source)}\t${encode(result.output)}\n`);
      logTranslation(request.source, result.output, result.route, Date.now() - started);
    } catch (error) {
      process.stdout.write(`ERROR\t${id}\t${encode(error.message || String(error))}\n`);
    }
  }
} catch (error) {
  process.stdout.write(`FATAL\t${encode(error.message || String(error))}\n`);
  process.exitCode = 1;
}
