import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import test from 'node:test';
import { fileURLToPath } from 'node:url';
import {
  applyTerms, compileTerms, createChatPipeline, findTerms, parseUserTerms, termHints, negationPreserved, normalizeNumbers, numbersPreserved,
  ensureQuestion, isQuestion, joinClauses, parseChineseNumber, parsePhrasebook, parseSlang, phraseKey, repairSingleNumber,
  splitClauses,
} from '../translator/chat_pipeline.mjs';

const translator = path.join(path.dirname(fileURLToPath(import.meta.url)), '../translator');
const table = JSON.parse(fs.readFileSync(path.join(translator, 'dota_terms.json'), 'utf8'));
const terms = compileTerms(table);
const builtin = parsePhrasebook(fs.readFileSync(path.join(translator, 'dota_phrases.tsv'), 'utf8'));

test('Chinese numerals', () => {
  assert.equal(parseChineseNumber('九'), 9);
  assert.equal(parseChineseNumber('二十'), 20);
  assert.equal(parseChineseNumber('九十'), 90);
  assert.equal(parseChineseNumber('一百五'), 150);
  assert.equal(parseChineseNumber('三千二'), 3200);
  assert.equal(parseChineseNumber('两万'), 20000);
  assert.equal(parseChineseNumber('二三'), null);
});

test('only counted numerals are rewritten', () => {
  assert.equal(normalizeNumbers('九秒后隐身结束'), '9秒后隐身结束');
  assert.equal(normalizeNumbers('第二十分钟打盾'), '第20分钟打盾');
  assert.equal(normalizeNumbers('还差三百块'), '还差300块');
  for (const idiom of ['我们一起上', '十分危险', '等我一下', '一波推了', '一个人在下路'])
    assert.equal(normalizeNumbers(idiom), idiom);
});

test('hero and item nicknames become the English names teammates use', () => {
  assert.equal(applyTerms('白牛冲上路了', terms), 'Bara charge top了');
  assert.equal(applyTerms('白牛来了', terms), 'Bara来了');
  assert.equal(applyTerms('他没交黑皇杖', terms), '他没交BKB');
  assert.equal(applyTerms('还差300块出跳刀', terms), '还差300块出blink');
  assert.equal(applyTerms('沉默一下', terms), '沉默一下'); // ambiguous words stay Chinese
});

test('abilities, mixed Latin/Chinese forms and hero ults', () => {
  assert.equal(applyTerms('卡尔天火没中', terms), 'Invoker Sun Strike没中');
  assert.equal(applyTerms('我有A杖了', terms), '我有Aghs了');
  assert.equal(applyTerms('我有a杖了', terms), '我有Aghs了');
  assert.equal(applyTerms('他的冰女大好了', terms), '他的CM ult好了');
  assert.equal(applyTerms('猛犸大招没了', terms), 'Magnus ult没了');
  assert.equal(applyTerms('火枪大哥别送了', terms), 'Sniper大哥别送了'); // 大哥 is "bro", not an ult
});

test('homophone typos of names are tolerated, real words are not', () => {
  assert.equal(applyTerms('我A帐好了', terms), '我Aghs好了');
  assert.equal(applyTerms('阿杖好了', terms), 'Aghs好了');
  assert.equal(applyTerms('卡尔天伙没中', terms), 'Invoker Sun Strike没中');
  assert.deepEqual(findTerms('天伙', terms).map(h => [h.en, h.typo]), [['Sun Strike', true]]);
  for (const plain of ['这个限制太多', '小于三个人别打', '打招呼', '不到十分钟', '退退退'])
    assert.equal(applyTerms(plain, terms), plain);
  assert.equal(applyTerms('今天火枪很肥', terms), '今天Sniper很肥'); // not 今 + 天火
  assert.equal(applyTerms('小鱼来了', terms), 'Slark来了');
});

test("priorities: longest form, then category; the player's own terms win", () => {
  const t = compileTerms({ terms: [['大跳', 'big jump', 'hero', 60], ['大跳', 'blink', 'item', 70]] });
  assert.equal(applyTerms('出大跳', t), '出blink');
  const user = parseUserTerms('# mine\n天火\tSS\n老奶奶\tGrandma\n坏行\t中文\n');
  assert.deepEqual(user, [['天火', 'SS', 'user', 100], ['老奶奶', 'Grandma', 'user', 100]]);
  const mine = compileTerms(table, user);
  assert.equal(applyTerms('卡尔天火没中', mine), 'Invoker SS没中');
  assert.equal(applyTerms('老奶奶来了', mine), 'Grandma来了');
});

test('cloud hints list the terms of this message, typos included', () => {
  assert.deepEqual(termHints('卡尔天伙没中，等我A帐好了再打盾', terms),
    ['卡尔=Invoker', '天伙=Sun Strike', 'A帐=Aghs', '打盾=rosh']);
  assert.deepEqual(termHints('你好', terms), []);
});

test('meaning guards', () => {
  assert.ok(numbersPreserved('还差3000块', 'need 3k gold'));
  assert.ok(!numbersPreserved('9秒后', 'in 90s'));
  assert.ok(numbersPreserved('90秒', 'in 1:30'));
  assert.ok(!negationPreserved('他没交BKB', 'he used bkb'));
  assert.ok(negationPreserved('他没交BKB', "he didn't use bkb"));
  assert.ok(negationPreserved('要不要打盾', 'rosh?'));
  assert.equal(repairSingleNumber('9秒后隐身结束', 'invis ends in 90s'), 'invis ends in 9s');
  assert.equal(repairSingleNumber('9秒后和90秒', 'in 90s and 9s'), 'in 90s and 9s');
});

test('phrasebook ignores punctuation and user entries win', () => {
  assert.equal(phraseKey('等 我！'), '等我');
  assert.equal(builtin.get('我没大'), 'no ult');
  let calls = 0;
  const pipeline = createChatPipeline({
    translateRaw: () => { calls++; return 'x'; }, terms,
    phrasebook: () => new Map([...builtin, ...parsePhrasebook('撤\tbb back\n')]),
  });
  assert.deepEqual(pipeline('撤！'), { output: 'bb back', route: 'phrasebook', attempts: 0 });
  assert.equal(calls, 0);
});

test('pipeline retries variants and repairs a single slipped number', () => {
  const seen = [];
  const pipeline = createChatPipeline({
    translateRaw: text => { seen.push(text); return 'invis ends in 90s'; }, terms, phrasebook: () => new Map(),
  });
  const result = pipeline('九秒后隐身结束');
  assert.equal(result.output, 'invis ends in 9s');
  assert.equal(result.route, 'model-number-repair');
  assert.deepEqual(seen, ['9秒后隐身结束', '九秒后隐身结束']);
});

test('negation slip falls back to the next variant', () => {
  const pipeline = createChatPipeline({
    translateRaw: text => (text.includes('BKB') ? 'he used bkb' : "he didn't use his bkb"), terms,
    phrasebook: () => new Map(),
  });
  const result = pipeline('他没交黑皇杖');
  assert.equal(result.output, "he didn't use his bkb");
  assert.equal(result.route, 'model-retry1');
});

test('questions stay questions', () => {
  for (const q of ['小鹿有大没', '伐木机tp好了没？', '要不要打盾', '肉山好了吗', '你在哪？'])
    assert.ok(isQuestion(q), q);
  for (const s of ['我没大', '没买活别上高', '不然打不过'])
    assert.ok(!isQuestion(s), s);
  assert.equal(ensureQuestion('小鹿有大没', 'Ench has ult'), 'Ench has ult?');
  assert.equal(ensureQuestion('肉山好了吗', 'is rosh up?'), 'is rosh up?');
  assert.ok(negationPreserved('上路不见了', 'top mia'));
  assert.ok(negationPreserved('小鹿有大没', 'Ench has ult?'));
});

test('long messages are cut into clauses, short ones are not', () => {
  assert.deepEqual(splitClauses('我没大，你们先别开，等我十秒'), ['我没大', '你们先别开', '等我十秒']);
  assert.deepEqual(splitClauses('对面火枪有跳刀了你们小心别站一起'), ['对面火枪有跳刀了', '你们小心别站一起']);
  assert.deepEqual(splitClauses('别抢我的兵我是一号位你去拉野'), ['别抢我的兵', '我是一号位', '你去拉野']);
  // Pronouns that are objects or follow time words stay in their clause.
  for (const whole of ['等我十秒', '我们一起上', '你帮我看着小地图', '这波我没看到以为你在后面', '他们来抓我'])
    assert.deepEqual(splitClauses(whole), [whole], whole);
  assert.deepEqual(splitClauses('好的，走'), ['好的走']);
});

test('clauses are translated separately and joined', () => {
  const seen = [];
  const pipeline = createChatPipeline({
    translateRaw: text => { seen.push(text); return text.includes('跳刀') || text.includes('blink') ? 'Sniper has blink now.' : 'Careful, don\'t clump.'; },
    terms, phrasebook: () => builtin,
  });
  const result = pipeline('我没大，对面火枪有跳刀了你们小心别站一起');
  assert.equal(result.output, "no ult, Sniper has blink now, careful, don't clump");
  assert.match(result.route, /^split3:phrasebook\+model\+model$/);
  assert.equal(joinClauses(['Ench has ult?', 'Go now.'], new Set()), 'Ench has ult?, go now');
});

test('slang becomes the English teammates use', () => {
  assert.equal(applyTerms('我先撤了没血了', terms), '我先撤了low hp了');
  assert.equal(applyTerms('我是一号位你去拉野', terms), '我是pos 1你去pull');
});
