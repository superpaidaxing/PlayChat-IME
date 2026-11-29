"""Build the Dota 2 pinyin patch (dota_dictionary.tsv) merged into msime.db by the PlayChat Server.

Columns: key \t jp \t value \t top|add \t weight. "top" = rank first for its full pinyin.
Usage: build_dota_dictionary.py <out.tsv> [--report <msime.db>]
"""
import hashlib
import json
import sqlite3
import sys
from pathlib import Path

from pypinyin import Style, lazy_pinyin

LEX = Path(__file__).resolve().parent / "dota2_sea_slang_master.json"

# Chat words that a Dota player types constantly; many are missing from or buried in the general dictionary.
CHAT_WORDS = """买活 交买活 没买活 有买活 留买活 真眼 假眼 插眼 排眼 反眼 买眼 开雾 破雾 撒粉 没大 有大 大好了 没蓝 有蓝 回蓝
先切 先手 开团 反打 反手 集火 秒了 秒掉 切后排 保后排 拉扯 绕后 撤退 后撤 撤了 回家 回城 交TP 断TP 断兵 卡位
带线 带下 带上 带中 推线 控线 推高 上高 逼高 守高 拆塔 拆家 破路 超级兵 兵营 一塔 二塔 三塔 高地
拉野 拉双野 囤野 封野 刷野 打野 抢符 控符 神符 双倍符 隐身符 赏金符 智慧符 莲花池 魔方 打盾 偷盾 抢盾 拿盾 盾在 肉山
中路 上路 下路 优势路 劣势路 野区 三角区 河道 高台 泉水 一号位 二号位 三号位 四号位 五号位 劣单 中单 大哥 辅助
抓人 抓中 抓下 抓上 反蹲 蹲人 游走 支援 消失了 不见了 没看见 有人 没人 在哪 来了 快来 等我 等等我 等人 等大
残血 满血 大药 小药 吃树 芒果 魔棒 鸡 买鸡 送鸡 飞鞋 假腿 相位 秘法 绿鞋 点金 跳刀 推推 黑皇 羊刀 吹风 微光 绿杖
被控 被晕 晕了 沉默了 缴械 隐身了 隐身 真身 幻象 分身 召唤 熊灵 陷阱 炸弹 地雷 钩子 冲脸 后排 前排 坦克 输出
逆风 顺风 优势 劣势 经济 经验 补刀 反补 对线 换线 换路 双人路 单人路 发育 起飞 爆炸 团灭 一波 速推 拖后期 后期
暂停 掉线 重连 卡了 延迟 打字 别吵 别骂 加油 稳住 好好打 打得好 我的锅 我背锅 抱歉 对不起 谢谢 辛苦了 投了 打完
""".split()

# Readings pypinyin gets wrong in Dota context.
OVERRIDES = {"撒粉": "sa'fen", "囤野": "tun'ye", "强袭": "qiang'xi", "大屁股": "da'pi'gu", "朗戈": "lang'ge",
             "了不起": "liao'bu'qi", "重连": "chong'lian", "长矛": "chang'mao", "幻影长矛手": "huan'ying'chang'mao'shou",
             "露娜": "lu'na", "宙斯": "zhou'si", "神谕": "shen'yu", "撼地者": "han'di'zhe", "血精石": "xue'jing'shi",
             "缚灵索": "fu'ling'suo", "秒了": "miao'le", "晕了": "yun'le", "来了": "lai'le", "沉默了": "chen'mo'le",
             "消失了": "xiao'shi'le", "不见了": "bu'jian'le", "卡了": "ka'le", "大好了": "da'hao'le", "撤了": "che'le",
             "隐身了": "yin'shen'le", "投了": "tou'le", "辛苦了": "xin'ku'le", "便宜": "pian'yi"}

SKIP = {"大", "盾", "粉", "雾", "鸡", "兽", "獸", "陈", "拉", "睡", "钻", "B"}


def key_of(word):
    if word in OVERRIDES:
        return OVERRIDES[word]
    syllables = lazy_pinyin(word, style=Style.NORMAL, errors="ignore", v_to_u=False)
    if len(syllables) != len(word):
        return None
    return "'".join(s.replace("ü", "v") for s in syllables)


def jp_of(key):
    return "".join(s[0] for s in key.split("'"))


def build_rows(data, extra_words=()):
    """Rows (key, jp, word, top|add, weight) for heroes, items, abilities, chat words, extra words, combos."""
    words = []
    for h in data["heroes"]:
        words += h["zh_aliases"] + [h["official_zh"]]
    for it in data["items"]:
        words += it["zh"]
    for m in data["abilities_and_mechanics"]:
        words += m["zh"]
    words += CHAT_WORDS
    words += list(extra_words)
    rows, seen = [], set()
    for w in words:
        if not w or w in SKIP or len(w) < 2 or any(ch.isascii() for ch in w) or w in seen:
            continue
        key = key_of(w)
        if not key or not all(s.isalpha() and s.islower() for s in key.split("'")):
            print("skip", w, key)
            continue
        seen.add(w)
        rows.append((key, jp_of(key), w, "top", 200000))
    # Exact-key phrases: the sentence decoder ranks a dictionary row whose pinyin equals the whole input first, so
    # common "prefix + Dota noun" chat chunks come out right even though the n-gram model has never seen the noun.
    def short(word):
        return 2 <= len(word) <= 4 and not any(ch.isascii() for ch in word) and word not in SKIP
    heroes = sorted({a for h in data["heroes"] for a in h["zh_aliases"] if short(a)})
    things = sorted({a for it in data["items"] for a in it["zh"] if short(a)} |
                    {"大招", "大", "买活", "TP"} - {"TP"} | {a for m in data["abilities_and_mechanics"][:3] for a in m["zh"] if short(a)})
    things.append("大")
    combos = []
    for t in things:
        for pre in ("没", "有", "我没", "我有", "没有", "他没", "他有", "对面没", "对面有", "交", "出", "买", "留", "等"):
            combos.append(pre + t)
    for h in heroes:
        for pre in ("对面", "我们", "先切", "先抓", "集火", "保护", "小心", "去抓", "等"):
            combos.append(pre + h)
        for post in ("没大", "有大", "没买活", "有买活", "来了", "消失了", "不见了", "在哪"):
            combos.append(h + post)
    for w in combos:
        if w in seen:
            continue
        key = key_of(w)
        if not key or not all(s.isalpha() and s.islower() for s in key.split("'")):
            continue
        seen.add(w)
        rows.append((key, jp_of(key), w, "add", 150000))
    return rows


def main():
    out = Path(sys.argv[1])
    data = json.loads(LEX.read_text())
    rows = build_rows(data)
    body = "".join(f"{k}\t{j}\t{v}\t{p}\t{wt}\n" for k, j, v, p, wt in rows)
    version = hashlib.sha256(body.encode()).hexdigest()[:16]
    out.write_text(f"# PlayChat Dota 2 pinyin patch (heroes, items, abilities, chat words)\n# version {version}\n" + body)
    print(len(rows), "rows, version", version)
    if "--report" in sys.argv:
        db = sqlite3.connect(f"file:{sys.argv[sys.argv.index('--report') + 1]}?mode=ro", uri=True)
        missing = buried = 0
        for key, _, word, _, _ in rows:
            n = key.count("'") + 1
            table = f"tbl_{n if n <= 7 else 'others'}_{key[0]}"
            ranked = [r[0] for r in db.execute(f"select value from {table} where key=? order by weight desc", (key,))]
            if word not in ranked:
                missing += 1
            elif ranked.index(word) > 0:
                buried += 1
        print(f"before patch: missing {missing}, not first {buried}, already first {len(rows) - missing - buried}")


if __name__ == "__main__":
    main()
