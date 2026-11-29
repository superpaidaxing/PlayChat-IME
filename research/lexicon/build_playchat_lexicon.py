"""Build both PlayChat Dota lexicons from one source (beta.11).

Outputs
  translator/dota_terms.json    v2 term table for the translator: [zh, en, kind, prio, pinyin] rows, plus the
                                pinyin index and real-word lists used for homophone-typo tolerance at runtime.
  dota/dota_dictionary.tsv      pinyin patch merged into msime.db by the Server (candidate ranking).

Sources: dota2_sea_slang_master.json (heroes, items, mechanics), valve_official_zh_en.json (official hero
ability names), playchat_curated.tsv (hand-written nicknames, abilities, mixed forms like A杖), the
translator's dota_slang.tsv, and the pristine msime.db for word frequencies.

Usage: build_playchat_lexicon.py <msime.db> [--report]
"""
import hashlib
import json
import re
import sqlite3
import sys
from pathlib import Path

from pypinyin import Style, lazy_pinyin

HERE = Path(__file__).resolve().parent
PROJECT = HERE.parents[1]   # repository root
PLAYCHAT = PROJECT / "playchat"
sys.path.insert(0, str(HERE))
import build_dota_dictionary as old  # noqa: E402

PRIO = {"user": 100, "slang": 90, "ability": 80, "item": 70, "hero": 60, "mechanic": 50, "official": 40}
# Aliases that are also ordinary words or other Dota concepts; the model handles them in context.
AMBIGUOUS = {"沉默", "赏金", "末日", "支配", "分身", "刷新", "天堂", "深渊", "全能", "混沌", "神灵", "流浪", "先锋",
             "凤凰", "宝石", "瓶子", "盘子", "以太", "陈", "兽", "獸", "大兽", "大", "盾", "粉", "雾", "虚空", "风行",
             "女王", "军团", "圣骑士", "魔杖", "法衣", "祭品", "漩涡", "相位", "秘法", "大圣", "大哥", "辅助",
             "灯", "传送门", "基地", "前哨", "观察者", "狂暴", "并列", "地震", "降临", "牺牲"}
# Never a reason to refuse a term match: these characters start countless words (不买, 去推, 打肉).
FUNCTION_CHARS = set("不没有要去在的了是打买先给把被让叫跟和与我你他她它们这那个就也都还再又才很太好快能会想来出交开放")
# Pinyin candidate ranking: a Dota word does not push a much more common word off first place, unless listed here.
DOTA_WINS = {"有蓝", "交大", "跳刀", "买活", "开雾", "插眼", "真眼", "假眼", "肉山", "打盾", "推推", "羊刀", "黑皇", "敌法", "火枪",
             "小鱼", "白牛", "天火", "卡尔"}
COMMON_WORD = 300000      # msime weight of a very common word (限制 500607, 大于 360165, 今天 501272)
REAL_WORD = 2000          # msime weight above which a homophone counts as a real word, not a typo


def read_curated():
    rows = []
    for line in (HERE / "playchat_curated.tsv").read_text().splitlines():
        if not line.strip() or line.startswith("#"):
            continue
        zh, en, kind = (line.split("\t") + ["", ""])[:3]
        rows.append((zh.strip(), en.strip(), kind.strip()))
    return rows


def read_slang():
    rows = []
    for line in (PLAYCHAT / "translator/dota_slang.tsv").read_text().splitlines():
        if not line.strip() or line.startswith("#"):
            continue
        zh, en = line.split("\t")[:2]
        rows.append((zh.strip(), en.strip(), "slang"))
    return rows


def han(text):
    return re.fullmatch(r"[一-鿿]+", text) is not None


def units_of(zh):
    """Matching units: Han characters by pinyin (context-aware), ASCII letter runs as lowercase literals."""
    out = []
    for part in re.findall(r"[A-Za-z]+|[一-鿿]+|.", zh):
        if han(part):
            syl = lazy_pinyin(part, style=Style.NORMAL, errors="ignore", v_to_u=False)
            if len(syl) != len(part):
                return None
            out += syl
        elif part.isascii() and part.isalnum():
            out.append(part.lower())
        else:
            return None
    return out


def collect_terms():
    master = json.loads((HERE / "dota2_sea_slang_master.json").read_text())
    valve = json.loads((HERE / "valve_official_zh_en.json").read_text())
    terms, blocked = {}, set(AMBIGUOUS)

    # local = also substituted before the offline model. Only names and the beta.10 slang list: other English chat
    # words inside Chinese confuse the small model (河道 -> river came out as "Raver"); the cloud still gets them.
    def add(zh, en, kind, curated=False, local=None):
        if not zh or not en or kind not in PRIO or (zh in blocked and kind != "slang"):
            return
        if zh.isascii() or len(zh) < 2 or re.search(r"[一-鿿]", en):
            return
        prio = PRIO[kind] + (1 if curated else 0)   # hand-written rows win ties
        if local is None:
            local = kind in ("hero", "item", "ability", "official")
        if zh not in terms or prio > terms[zh][2]:
            terms[zh] = (en, kind, prio, local)

    heroes = {h["internal_name"].removeprefix("npc_dota_hero_") for h in valve["heroes"]}
    for a in valve["abilities"]:
        prefix = next((h for h in heroes if a["internal_name"].startswith(h + "_")), None)
        if prefix and han(a["zh"]) and len(a["zh"]) >= 3 and a["en"]:
            add(a["zh"], a["en"], "official")
    for m in master["abilities_and_mechanics"]:
        for zh in m["zh"]:
            add(zh, m["en"], "mechanic")
    for h in master["heroes"]:
        for zh in h["zh_aliases"]:
            add(zh, h["en_short"], "hero")
    for it in master["items"]:
        for zh in it["zh"]:
            add(zh, it["short"], "item")
    for zh, en, kind in read_slang():
        add(zh, en, kind, local=True)
    # "<hero>大" / "<hero>大招" = that hero's ult, the way SEA players write it (冰女大 -> CM ult).
    for h in master["heroes"]:
        for zh in h["zh_aliases"]:
            if han(zh) and len(zh) >= 2 and zh not in blocked:
                add(zh + "大", h["en_short"] + " ult", "ability")
                add(zh + "大招", h["en_short"] + " ult", "ability")
    for zh, en, kind in read_curated():
        if kind == "block":
            blocked.add(zh)
            terms.pop(zh, None)
        else:
            add(zh, en, kind, curated=True)
    return terms, master


def load_db(path):
    db = sqlite3.connect(f"file:{path}?mode=ro", uri=True)
    tables = [r[0] for r in db.execute("select name from sqlite_master where type='table' and name like 'tbl_%'")]
    return db, tables


def lookup(db, key):
    n = key.count("'") + 1
    table = f"tbl_{n if n <= 7 else 'others'}_{key[0]}"
    try:
        return db.execute(f"select value, weight from {table} where key=? order by weight desc", (key,)).fetchall()
    except sqlite3.OperationalError:
        return []


def main():
    db_path = sys.argv[1]
    db, tables = load_db(db_path)
    terms, master = collect_terms()

    # ---------- translator table ----------
    rows, syllables = [], set()
    for zh, (en, kind, prio, local) in terms.items():
        units = units_of(zh)
        if not units:
            continue
        rows.append([zh, en, kind, prio, " ".join(units), 1 if local else 0])
        for part in re.findall(r"[一-鿿]+", zh):
            syllables.update(lazy_pinyin(part, style=Style.NORMAL, v_to_u=False))
    rows.sort(key=lambda r: (-len(r[0]), -r[3], r[0]))

    # Characters the IME offers for a term syllable (its own single-character table, so rare readings such as
    # 还 = fu never count): a homophone typo is a wrong pick from exactly these candidates.
    index = {}
    for t in tables:
        if t.startswith("tbl_1_"):
            for key, value, weight in db.execute(f"select key, value, weight from {t} where weight >= 100"):
                if key in syllables and len(value) == 1 and han(value):
                    index.setdefault(key, set()).add(value)
    pinyin_index = {s: "".join(sorted(cs)) for s, cs in sorted(index.items())}

    # Real words that sound like a term (限制 for 先知, 小于 for 小鱼): never treated as typos.
    real = set()
    for zh, en, kind, prio, py, _ in rows:
        if not han(zh):
            continue
        for value, weight in lookup(db, py.replace(" ", "'")):
            if value != zh and weight >= REAL_WORD and han(value) and value not in terms:
                real.add(value)
    # Common two-character words (今天, 招呼): a term whose first character closes such a word with the character
    # before it (今天火枪 is not 天火), or a typo whose last character opens one, is most likely not the term.
    common = set()
    for t in tables:
        if t.startswith("tbl_2_"):
            common.update(v for v, w in db.execute(f"select value, weight from {t} where weight >= 100000")
                          if len(v) == 2 and han(v))
    body = {"version": 2, "source": "build_playchat_lexicon.py (master v5 + valve abilities + curated + slang)",
            "kinds": PRIO, "terms": rows, "pinyin": pinyin_index,
            "real_words": sorted(real),
            "common_words": "".join(sorted(common)), "function_chars": "".join(sorted(FUNCTION_CHARS))}
    out = PLAYCHAT / "translator/dota_terms.json"
    out.write_text(json.dumps(body, ensure_ascii=False, separators=(",", ":")) + "\n")
    print(f"terms {len(rows)} ({', '.join(f'{k} {sum(r[2] == k for r in rows)}' for k in PRIO)}), "
          f"pinyin {len(pinyin_index)} syllables / {sum(len(v) for v in pinyin_index.values())} chars, "
          f"real {len(real)}, common {len(common)}, {out.stat().st_size} bytes")

    # ---------- pinyin patch ----------
    extra = [zh for zh in terms if han(zh)]
    patch = old.build_rows(master, extra)
    seen = {r[2] for r in patch}
    # Mixed forms whose letters are themselves pinyin syllables (A杖 = a'zhang).
    for zh in terms:
        if not han(zh) and zh not in seen and re.fullmatch(r"[AaEeOo][一-鿿]+", zh) and zh[0].isupper():
            key = "'".join(units_of(zh))
            patch.append((key, old.jp_of(key), zh, "top", 200000))
            seen.add(zh)
    final, demoted, restored = [], [], []
    for key, jp, word, mode, weight in patch:
        if mode == "top" and word not in DOTA_WINS and han(word):
            ranked = lookup(db, key)
            own = next((w for v, w in ranked if v == word), 0)
            rival = next(((v, w) for v, w in ranked if v != word), None)
            if rival and rival[1] >= COMMON_WORD and rival[1] >= 5 * max(own, 1):
                final.append((key, jp, word, "add", 150000))
                final.append((key, jp, rival[0], "top", 200000))   # undoes an earlier boost on upgraded PCs
                demoted.append(f"{word}<{rival[0]}")
                continue
        final.append((key, jp, word, mode, weight))
    text = "".join(f"{k}\t{j}\t{v}\t{p}\t{wt}\n" for k, j, v, p, wt in final)
    version = hashlib.sha256(text.encode()).hexdigest()[:16]
    dic = PLAYCHAT / "dota/dota_dictionary.tsv"
    dic.write_text("# PlayChat Dota 2 pinyin patch (heroes, items, abilities, chat words; common words keep first place)\n"
                   f"# version {version}\n" + text)
    print(f"pinyin patch {len(final)} rows (top {sum(r[3] == 'top' for r in final)}), version {version}; "
          f"common word kept first for {len(demoted)}: {' '.join(demoted)}")


if __name__ == "__main__":
    main()
