// Dota 2 chat pipeline around the raw zh->en model: phrasebook, source normalization, meaning guards.
// Pure functions only; file access is injected so the evaluator and the worker run the same code.

const DIGITS = { 零: 0, 〇: 0, 一: 1, 二: 2, 两: 2, 俩: 2, 三: 3, 四: 4, 五: 5, 六: 6, 七: 7, 八: 8, 九: 9 };
const SMALL_UNITS = { 十: 10, 百: 100, 千: 1000 };

// Parses a Chinese numeral such as 九, 二十, 一百五, 三千二, 两万, 九十. Returns null when not a pure numeral.
export function parseChineseNumber(text) {
  if (!text) return null;
  let total = 0, section = 0, digit = null, lastUnit = 1;
  for (const ch of text) {
    if (ch in DIGITS) {
      if (digit !== null) return null; // 二三 is not a number we rewrite
      digit = DIGITS[ch];
    } else if (ch in SMALL_UNITS) {
      const unit = SMALL_UNITS[ch];
      section += (digit === null ? 1 : digit) * unit;
      digit = null; lastUnit = unit;
    } else if (ch === '万') {
      section += digit ?? 0; digit = null;
      total += (section || 1) * 10000; section = 0; lastUnit = 10000;
    } else return null;
  }
  if (digit !== null) {
    // 一百五 -> 150, 三千二 -> 3200 (colloquial trailing digit means the next lower unit)
    section += lastUnit >= 100 && text.length >= 3 ? digit * (lastUnit / 10) : digit;
  }
  return total + section;
}

// Only rewrite numerals that are followed by a counting unit used in game chat, so idioms such as 一起, 一下,
// 十分, 一点 stay untouched.
const NUMERAL = '[零〇一二两俩三四五六七八九十百千万]+';
const UNIT = '(?:秒|分钟|分半|min|级|块|金|千金|号位|塔|波|个人|人|次|层|格|刀|k|K|w|W|万金)';
const NUMERAL_RE = new RegExp(`(第)?(${NUMERAL})(?=${UNIT})`, 'gu');

export function normalizeNumbers(text) {
  return text.replace(NUMERAL_RE, (match, ordinal, numeral) => {
    const value = parseChineseNumber(numeral);
    if (value === null || (value === 1 && !ordinal && /^一/.test(numeral) && numeral.length === 1)) {
      // 一波/一个人 are idiomatic ("all in", "alone"); keep 一 as is.
      return match;
    }
    return (ordinal || '') + String(value);
  });
}

// Slang rows (中文<TAB>English) join the hero/item terms in the same longest-match replacement.
export function parseSlang(tsv) {
  const rows = [];
  for (const raw of String(tsv || '').split(/\r?\n/)) {
    const line = raw.trim();
    if (!line || line.startsWith('#')) continue;
    const [zh, en] = line.split('\t');
    if (zh && en && !/\p{Script=Han}/u.test(en)) rows.push([zh.trim(), en.trim(), 'slang']);
  }
  return rows;
}

// Category priorities (same as build_playchat_lexicon.py). At one position the longest written form wins; between
// equally long forms the higher priority wins. The player's own terms (playchat-terms.tsv) beat everything.
export const KIND_PRIO = { user: 100, slang: 90, ability: 80, item: 70, hero: 60, mechanic: 50, official: 40 };
// Only names (heroes, items, abilities) tolerate homophone typos; chat words are too close to ordinary words.
const TYPO_KINDS = new Set(['user', 'ability', 'item', 'hero', 'official']);
const HAN = /\p{Script=Han}/u;
const PLAIN_CHARS = new Set('大小老一二三四五上下中前后左右对面人子头王女男心手大家');
const ALNUM = /[A-Za-z0-9]/;

function unitsOfText(zh, charReadings) {
  // ASCII runs are literal units; each Han character needs exactly one known reading (player rows have no pinyin).
  const units = [];
  for (const part of String(zh).match(/[A-Za-z0-9]+|./gu) || []) {
    if (ALNUM.test(part[0])) units.push(part.toLowerCase());
    else if (HAN.test(part)) {
      const r = charReadings.get(part);
      if (!r || r.length !== 1) return null;
      units.push(r[0]);
    } else return null;
  }
  return units;
}

// rows: [zh, en, kind, prio?, pinyin?, local?]; table v2 also brings the pinyin index and real-word lists.
// The result's .localTerms holds the rows also substituted before the offline model (local !== 0).
export function compileTerms(table, extra = []) {
  const all = [...(table?.terms || []), ...extra];
  const rows = buildLexicon(table, all);
  rows.localTerms = buildLexicon(table, all.filter(r => Array.isArray(r) && r[5] !== 0));
  return rows;
}

function buildLexicon(table, input) {
  const best = new Map();
  for (const r of input) {
    if (!Array.isArray(r) || !r[0] || !r[1]) continue;
    const row = [String(r[0]), String(r[1]), r[2] || 'slang', Number.isFinite(r[3]) ? r[3] : (KIND_PRIO[r[2]] ?? 50), r[4] || '', r[5] ?? 1];
    const key = row[0].toLowerCase();
    const had = best.get(key);
    if (!had || row[3] >= had[3]) best.set(key, row);
  }
  const rows = [...best.values()].sort((a, b) => b[0].length - a[0].length || b[3] - a[3]);
  const charReadings = new Map();
  for (const [syl, chars] of Object.entries(table?.pinyin || {}))
    for (const ch of chars) (charReadings.get(ch) || charReadings.set(ch, []).get(ch)).push(syl);
  const byFirst = new Map(), byUnit = new Map();
  for (const row of rows) {
    const k = row[0][0].toLowerCase();
    (byFirst.get(k) || byFirst.set(k, []).get(k)).push(row);
    if (!TYPO_KINDS.has(row[2])) continue;
    const units = row[4] ? row[4].split(' ') : unitsOfText(row[0], charReadings);
    if (!units || units.length < 2 || units.every(u => u === units[0])) continue;
    row.units = units;
    (byUnit.get(units[0]) || byUnit.set(units[0], []).get(units[0])).push(row);
  }
  const common = new Set();
  const words = table?.common_words || '';
  for (let i = 0; i + 1 < words.length; i += 2) common.add(words.slice(i, i + 2));
  rows.lexicon = {
    byFirst, byUnit, charReadings, common,
    real: new Set(table?.real_words || []),
    function: new Set(table?.function_chars || ''),
  };
  return rows;
}

// A 2-character Han term right after a character that forms a common word with its first character
// (今天火枪: 今天, so not 天火) is not the term. Function characters (不买活, 去推) never block.
function closesWordBefore(lex, text, i) {
  if (i === 0 || !lex) return false;
  const prev = text[i - 1];
  return HAN.test(prev) && !lex.function.has(prev) && lex.common.has(prev + text[i]);
}
function opensWordAfter(lex, text, end) {
  if (end >= text.length || !lex) return false;
  const next = text[end];
  return HAN.test(next) && !lex.function.has(next) && lex.common.has(text[end - 1] + next);
}

// Homophone typo of a name at position i (A帐 for A杖, 天伙 for 天火): same pinyin unit by unit, at least one unit
// written exactly as in the term, and the span is not itself a real word (限制 is not 先知, 小于 is not 小鱼).
function typoAt(lex, text, i) {
  const first = text[i];
  let keys;
  if (ALNUM.test(first)) keys = [text.slice(i).match(/^[A-Za-z0-9]+/)[0].toLowerCase()];
  else keys = lex.charReadings.get(first) || [];
  let found = null;
  for (const key of keys) {
    for (const row of lex.byUnit.get(key) || []) {
      let p = i, same = 0, ok = true;
      for (let u = 0; u < row.units.length && ok; u++) {
        const unit = row.units[u];
        const ch = text[p];
        if (ch && ALNUM.test(ch)) {
          const run = text.slice(p).match(/^[A-Za-z0-9]+/)[0];
          if (run.toLowerCase() !== unit) ok = false; else { same++; p += run.length; }
        } else if (ch && HAN.test(ch) && (lex.charReadings.get(ch) || []).includes(unit)) {
          // The correctly written character must be a telling one: 大还 shares only 大 with 大斧.
          if (row[0].includes(ch) && !PLAIN_CHARS.has(ch) && !lex.function.has(ch)) same++;
          p++;
        } else ok = false;
      }
      if (!ok || !same) continue;
      const surface = text.slice(i, p);
      if (surface.toLowerCase() === row[0].toLowerCase() || lex.real.has(surface) || lex.common.has(surface)) continue;
      if (/^\p{Script=Han}+$/u.test(surface) && surface.length === 2 && (closesWordBefore(lex, text, i) || opensWordAfter(lex, text, p)))
        continue;
      if (!found || surface.length > found.length || (surface.length === found.length && row[3] > found.row[3]))
        found = { row, length: surface.length };
    }
  }
  return found;
}

// Finds the terms of a message: [{at, surface, en, kind, prio, typo}] left to right, longest match first.
export function findTerms(text, terms) {
  const hits = [];
  if (!terms?.length) return hits;
  const lex = terms.lexicon;
  const lower = text.toLowerCase();
  for (let i = 0; i < text.length;) {
    let hit = null;
    const list = lex ? (lex.byFirst.get(lower[i]) || []) : terms;
    for (const row of list) {
      if (!lower.startsWith(row[0].toLowerCase(), i)) continue;
      // Latin forms must stand alone (no "bkb" inside "abkbc").
      if (ALNUM.test(row[0][0]) && i > 0 && ALNUM.test(text[i - 1])) continue;
      if (ALNUM.test(row[0].at(-1)) && ALNUM.test(text[i + row[0].length] || '')) continue;
      if (row[0].length === 2 && HAN.test(row[0][0]) && closesWordBefore(lex, text, i)) continue;
      // 火枪大哥 is "the Sniper bro", not Sniper's ult.
      if (row[0].endsWith('大') && opensWordAfter(lex, text, i + row[0].length)) continue;
      hit = { row, length: row[0].length, typo: false };
      break;
    }
    if (!hit && lex) {
      const t = typoAt(lex, text, i);
      if (t) hit = { ...t, typo: true };
    }
    if (hit) {
      hits.push({ at: i, surface: text.slice(i, i + hit.length), en: hit.row[1], kind: hit.row[2], prio: hit.row[3], typo: hit.typo });
      i += hit.length;
    } else i++;
  }
  return hits;
}

// Replaces Chinese hero/item/ability nicknames (and their homophone typos) with the English names teammates use.
export function applyTerms(text, terms) {
  if (!terms?.length) return text;
  let out = '', from = 0;
  for (const h of findTerms(text, terms)) {
    out += text.slice(from, h.at);
    const prev = out.slice(-1);
    out += (prev && ALNUM.test(prev) ? ' ' : '') + h.en;
    from = h.at + h.surface.length;
    if (from < text.length && ALNUM.test(text[from])) out += ' ';
  }
  return out + text.slice(from);
}

// Player's own lexicon (data folder playchat-terms.tsv): 中文<TAB>English[<TAB>类别]. Highest priority.
export function parseUserTerms(tsv) {
  return parseSlang(tsv).map(([zh, en]) => [zh, en, 'user', KIND_PRIO.user]);
}

// Cloud prompt hints: "surface=English" for the terms of this message, highest priority first, at most `max`.
export function termHints(text, terms, max = 16) {
  const seen = new Set();
  return findTerms(text, terms)
    .sort((a, b) => b.prio - a.prio || a.at - b.at)
    .filter(h => !seen.has(h.surface) && seen.add(h.surface))
    .slice(0, max)
    .sort((a, b) => a.at - b.at)
    .map(h => `${h.surface}=${h.en}`);
}

export function phraseKey(text) {
  return String(text).toLowerCase().replace(/[\s,，.。!！?？~～、;；:：…'"“”‘’]+/gu, '');
}

export function parsePhrasebook(tsv) {
  const map = new Map();
  for (const raw of String(tsv || '').split(/\r?\n/)) {
    const line = raw.trim();
    if (!line || line.startsWith('#')) continue;
    const [zh, en] = line.split('\t');
    if (!zh || !en || /\p{Script=Han}/u.test(en)) continue;
    const key = phraseKey(zh);
    if (key) map.set(key, en.trim());
  }
  return map;
}

const NUMBER_RE = /\d+(?:\.\d+)?/g;
function numbersIn(text) { return (text.match(NUMBER_RE) || []).map(Number); }
const EN_NUMBER_WORDS = { one: 1, two: 2, three: 3, four: 4, five: 5, six: 6, seven: 7, eight: 8, nine: 9, ten: 10,
  eleven: 11, twelve: 12, fifteen: 15, twenty: 20, thirty: 30, forty: 40, fifty: 50, hundred: 100, first: 1, second: 2,
  third: 3, fourth: 4, fifth: 5, once: 1, twice: 2, double: 2, both: 2, single: 1, solo: 1, alone: 1, a: 1, an: 1 };

// Every number the player typed must survive (3000 may be written 3k, 90 seconds may be 1:30).
export function numbersPreserved(source, output) {
  const want = numbersIn(source);
  if (!want.length) return true;
  const outText = output.toLowerCase();
  const have = new Set(numbersIn(outText));
  for (const word of outText.match(/[a-z]+/g) || []) if (word in EN_NUMBER_WORDS) have.add(EN_NUMBER_WORDS[word]);
  for (const m of outText.matchAll(/(\d+(?:\.\d+)?)\s*k\b/g)) have.add(Math.round(Number(m[1]) * 1000));
  for (const m of outText.matchAll(/(\d+):(\d{2})/g)) have.add(Number(m[1]) * 60 + Number(m[2]));
  return want.every(n => have.has(n) || (n >= 1000 && have.has(n / 1000)));
}

const ZH_NEG = /(没|不|别|未|无|勿|莫|甭|休想)/u;
const EN_NEG = /\b(no|not|never|none|nothing|without|nope|don'?t|dont|can'?t|cant|won'?t|isn'?t|aren'?t|wasn'?t|didn'?t|doesn'?t|haven'?t|hasn'?t|shouldn'?t|wouldn'?t|stop|avoid|careful|care|miss|missing|mia|ss|lack|out of|nobody|ignore|oom|instead|rather|un[a-z]+|lose|lost|fail(?:ed)?|empty|less|zero)\b|n't/i;
// Phrases where 不/没 does not negate the action.
const ZH_NEG_IDIOMS = /(了没[？?。.]*$|没[？?]$|[有好用出交]没$|有[^，,。没]{1,8}没[？?。.]*$|无聊|无语|别人|别的|特别|区别|告别|级别|分别|性别|类别|无敌|无论|无限|无辜|不朽|不断|不满|不舒服|不错|莫斯科|未来|未必|不错|(?<![打赢跑追杀拼斗干])不过|不然|要不|不行了吧|差不多|不少|不停|没事|没关系|不客气|不好意思|对不起|了不起|忍不住|来不及|不得不|不一定|不管|要不要|有没有|是不是|能不能|行不行|会不会|好不好|在不在|去不去|打不打|买没买|用没用|对不对)/gu;

export function negationPreserved(source, output) {
  const stripped = source.replace(ZH_NEG_IDIOMS, '');
  if (!ZH_NEG.test(stripped)) return true;
  return EN_NEG.test(output);
}

// Questions must stay questions: Chinese yes/no endings and explicit question marks.
const ZH_QUESTION = /([？?]\s*$|[吗呢嘛][？?。.!！]*\s*$|了没[？?。.]*\s*$|[有好用出交在]没[？?。.]*\s*$|有[^，,。没]{1,8}没[？?。.]*\s*$|有没有|是不是|要不要|能不能|行不行|好不好|会不会|在不在|对不对|可不可以)/u;
export function isQuestion(source) { return ZH_QUESTION.test(source); }
export function ensureQuestion(source, output) {
  if (!isQuestion(source) || /\?/.test(output)) return output;
  return output.replace(/[.!。！\s]+$/u, '') + '?';
}

export function guardsPass(source, output) {
  return numbersPreserved(source, output) && negationPreserved(source, output);
}

// When the player typed exactly one number and the model produced exactly one different number, the model's number
// is a decoding slip (e.g. 9 -> 90); put the typed number back.
export function repairSingleNumber(source, output) {
  const want = numbersIn(source);
  const got = output.match(NUMBER_RE) || [];
  if (want.length !== 1 || got.length !== 1 || /\d:\d/.test(output) || /\d+(?:\.\d+)?\s*k\b/i.test(output)) return output;
  return output.replace(NUMBER_RE, String(want[0]));
}

// ---- Long sentences: the small model drops later clauses when several are merged into one sentence, so a long
// message is cut into clauses, each clause goes through the same short-sentence path, and the English is joined.

const CLAUSE_PUNCT = /[，,；;。！!？?、\n]+|\s{2,}/u;
// Words that start a new clause in hurried chat without punctuation. Split happens BEFORE these.
const CLAUSE_CONNECTORS = ['然后', '要不然', '不然', '否则', '但是', '可是', '不过', '所以', '因为', '结果', '而且'];
// Subjects that usually start a new clause. Split before them only when the text before is a complete clause,
// i.e. it does not end with a verb or preposition that takes the pronoun as its object (等我, 帮你, 抓他...).
const CLAUSE_SUBJECTS = ['我们', '你们', '他们', '大家', '对面', '我', '你', '他', '谁'];
const OBJECT_TAKERS = new Set([...'等跟给帮救抓看和打让叫诉被把对离杀骂理待找追向替陪带教问求喊请骗冲晕控切同与抢跟靠告比是在为当着说放留要丢送护保守奶加跳拉压卖防管去到进往从回偷推出掉秒过', '以为', '知道', '觉得', '感觉', '发现', '看到', '听到', '告诉', '小心', '注意']);
// Characters and time words after which the sentence is not finished yet.
const NO_BREAK_AFTER = new Set([...'的地得一这那每在先再就都也还才又和与跟']);
const NO_BREAK_AFTER_WORDS = ['下次', '下一波', '这一波', '下波', '下把', '这次', '这把', '这波', '现在', '刚才', '刚刚', '等下', '待会', '一会', '马上', '然后', '以后', '之后', '的时候', '其实', '如果', '要是'];
// A lone 我/你/他 starts a clause only when what follows reads like a predicate.
const SINGLE_SUBJECT_NEXT = /^(?:[先去在就再也没不要会来刚已有是可得能马被把都还又给帮跳开放买出拿TtＴ]|马上|已经|可以|现在|刚才)/u;
const MIN_CLAUSE = 3; // Han characters

function hanLength(text) { return (text.match(/\p{Script=Han}|[A-Za-z0-9]+/gu) || []).length; }

function splitUnpunctuated(text) {
  const cuts = new Set();
  for (const word of CLAUSE_CONNECTORS) {
    for (let i = text.indexOf(word, 1); i > 0; i = text.indexOf(word, i + 1)) {
      // 打不过/跑不过 are verb complements ("can't beat"), not the connector 不过 ("but").
      if (word === '不过' && /[打赢跑追杀拼斗干比]/u.test(text[i - 1])) continue;
      cuts.add(i);
    }
  }
  for (let i = 1; i < text.length; i++) {
    const subject = CLAUSE_SUBJECTS.find(w => text.startsWith(w, i));
    if (!subject) continue;
    const before = text.slice(0, i);
    const last = before.slice(-1), last2 = before.slice(-2);
    if (OBJECT_TAKERS.has(last) || OBJECT_TAKERS.has(last2) || NO_BREAK_AFTER.has(last)) continue;
    if (NO_BREAK_AFTER_WORDS.some(w => before.endsWith(w))) continue;
    if (subject.length === 1 && !SINGLE_SUBJECT_NEXT.test(text.slice(i + 1))) continue;
    if (CLAUSE_SUBJECTS.some(w => w.length === 2 && text.startsWith(w, i - 1))) continue;
    cuts.add(i);
    i += subject.length - 1;
  }
  const pieces = [];
  let start = 0;
  for (const cut of [...cuts].sort((a, b) => a - b)) {
    const left = text.slice(start, cut), rest = text.slice(cut);
    if (hanLength(left) < MIN_CLAUSE || hanLength(rest) < MIN_CLAUSE) continue;
    pieces.push(left); start = cut;
  }
  pieces.push(text.slice(start));
  return pieces;
}

// Returns the clauses of a message. Short messages come back as one clause.
export function splitClauses(text, { unpunctuated = true } = {}) {
  const parts = String(text).split(CLAUSE_PUNCT).map(s => s.trim()).filter(Boolean);
  const out = [];
  for (const part of parts) {
    if (unpunctuated && hanLength(part) >= 2 * MIN_CLAUSE) out.push(...splitUnpunctuated(part));
    else out.push(part);
  }
  // A dangling fragment (e.g. a lone 好 or 哈哈) joins the clause before it.
  const merged = [];
  for (const part of out) {
    if (merged.length && hanLength(part) < 2) merged[merged.length - 1] += part;
    else merged.push(part);
  }
  return merged.length ? merged : [String(text)];
}

export function joinClauses(outputs, keepCase = new Set()) {
  return outputs.map((raw, index) => {
    let text = raw.trim().replace(/[.。!！,，;；\s]+$/u, '');
    if (index > 0) {
      const word = text.match(/^[A-Za-z']+/)?.[0] || '';
      if (word && !/^I(?:'|$)/.test(word) && !keepCase.has(word) && !/^[A-Z]{2,}/.test(word))
        text = text[0].toLowerCase() + text.slice(1);
    }
    return text;
  }).filter(Boolean).join(', ');
}

// translateRaw(text) -> string (throws on engine errors). Returns {output, route, attempts}.
export function createChatPipeline({ translateRaw, terms = [], phrasebook = () => new Map(), split = true }) {
  const keepCase = new Set(terms.map(row => String(row[1]).split(/\s+/)[0]));

  function translateOne(source, phrases) {
    const hit = phrases.get(phraseKey(source));
    if (hit) return { output: hit, route: 'phrasebook', attempts: 0 };
    const numeric = normalizeNumbers(source);
    const variants = [];
    for (const v of [applyTerms(numeric, terms.localTerms || terms), numeric, source]) if (!variants.includes(v)) variants.push(v);
    let first = null, attempts = 0, lastError = null;
    for (const [index, variant] of variants.entries()) {
      let output;
      try { output = translateRaw(variant); } catch (error) { lastError = error; continue; }
      attempts++;
      if (first === null) first = output;
      if (guardsPass(numeric, output))
        return { output: ensureQuestion(source, output), route: index === 0 ? 'model' : `model-retry${index}`, attempts };
    }
    if (first === null) throw lastError || new Error('翻译失败');
    const repaired = repairSingleNumber(numeric, first);
    if (repaired !== first && guardsPass(numeric, repaired))
      return { output: ensureQuestion(source, repaired), route: 'model-number-repair', attempts };
    return { output: ensureQuestion(source, first), route: 'model-unguarded', attempts };
  }

  return function translate(source) {
    const phrases = phrasebook();
    const whole = phrases.get(phraseKey(source));
    if (whole) return { output: whole, route: 'phrasebook', attempts: 0 };
    const mode = typeof split === 'object' ? split : {};
    const clauses = split ? splitClauses(source, mode) : [source];
    if (clauses.length < 2) return translateOne(source, phrases);
    // Hurried chat typed without punctuation is always translated clause by clause (the model merges and drops
    // clauses there). With punctuation, keep the fluent whole-sentence translation unless it lost a clause.
    const typed = /[，,；;。！!？?、]/u.test(source.trim().replace(/[。！!？?.~～]+$/u, ''));
    const always = mode.always ?? !typed;
    const parts = clauses.map(clause => translateOne(clause, phrases));
    const full = always ? { output: '', route: 'skipped', attempts: 0 } : translateOne(source, phrases);
    const attempts = full.attempts + parts.reduce((sum, r) => sum + r.attempts, 0);
    const lost = parts.findIndex(part => clauseCovered(part.output, full.output) < (mode.coverage ?? 0.34));
    if (lost < 0 && !always) return { ...full, route: `whole${clauses.length}:${full.route}`, attempts };
    return {
      output: joinClauses(parts.map(r => r.output), keepCase),
      route: `split${clauses.length}:` + parts.map(r => r.route).join('+'),
      attempts,
    };
  };
}

const STOP = new Set(('a an the to is are was were be been am i you we he she it they me my your our his her their them him us ' +
  'this that these those and or but so of in on at for with from by as if then just now pls please let let\'s lets ' +
  'will would can could should going go get got do does did have has had ok okay').split(' '));
function contentWords(text) {
  return (String(text).toLowerCase().match(/[a-z0-9']+/g) || [])
    .map(w => w.replace(/'s$/, '').replace(/(?:ing|ed|es|s)$/, ''))
    .filter(w => w.length > 1 && !STOP.has(w));
}
// Share of a clause translation's content words that appear in the whole-sentence translation.
export function clauseCovered(clauseOutput, wholeOutput) {
  const want = contentWords(clauseOutput);
  if (!want.length) return 1;
  const have = new Set(contentWords(wholeOutput));
  return want.filter(w => have.has(w)).length / want.length;
}

// Chat-ready English: ASCII punctuation, a space after sentence punctuation, single spaces.
export function tidyEnglish(text) {
  return String(text)
    .replace(/，/g, ', ').replace(/。/g, '. ').replace(/！/g, '! ').replace(/？/g, '? ').replace(/；/g, '; ').replace(/：/g, ': ')
    .replace(/[\u2018\u2019]/g, "'").replace(/[\u201c\u201d]/g, '"')
    .replace(/([a-z][.!?,;])([A-Z][a-z])/g, '$1 $2')
    .replace(/\s+([,.!?;:])/g, '$1').replace(/\s+/g, ' ').trim();
}
