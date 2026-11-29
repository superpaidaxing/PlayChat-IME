#!/usr/bin/env python3
"""Fetch official Valve Dota 2 bilingual (zh-CN / en-US) heroes, items, abilities, and chatwheel references."""

from __future__ import annotations

import html
import json
import re
import urllib.request
from datetime import datetime, timezone
from pathlib import Path

OUT_PATH = Path(__file__).resolve().parent / "valve_official_zh_en.json"
UA = "Mozilla/5.0 (compatible; PlayChatDota2Research/1.0)"

HTML_TAG_RE = re.compile(r"<[^>]+>")
WS_RE = re.compile(r"\s+")
PLACEHOLDER_RE = re.compile(r"^[\d\W_]+$|%s|%\w+%|\{s:|\{d:|ability_base|empty_ability|special_bonus_unique", re.I)
HAN_RE = re.compile(r"[\u4e00-\u9fff]")


def fetch_json(url: str) -> dict:
    req = urllib.request.Request(url, headers={"User-Agent": UA})
    with urllib.request.urlopen(req, timeout=20) as resp:
        return json.loads(resp.read().decode("utf-8"))


def fetch_text(url: str) -> str:
    req = urllib.request.Request(url, headers={"User-Agent": UA})
    with urllib.request.urlopen(req, timeout=20) as resp:
        return resp.read().decode("utf-8", errors="replace")


def clean_str(s: str | None) -> str:
    if not s:
        return ""
    s = html.unescape(s)
    s = HTML_TAG_RE.sub("", s)
    s = WS_RE.sub(" ", s).strip()
    return s


def align_by_id(zh_items: list[dict], en_items: list[dict], kind: str) -> list[dict]:
    en_map = {item["id"]: item for item in en_items if "id" in item}
    results = []
    seen_pairs = set()
    for z in zh_items:
        item_id = z.get("id")
        internal_name = (z.get("name") or "").strip()
        zh_name = clean_str(z.get("name_loc"))
        en_obj = en_map.get(item_id, {})
        en_name = clean_str(en_obj.get("name_loc") or z.get("name_english_loc"))
        if not zh_name or not en_name:
            continue
        if PLACEHOLDER_RE.search(zh_name) or PLACEHOLDER_RE.search(en_name):
            continue
        if zh_name.lower() == en_name.lower() and not HAN_RE.search(zh_name):
            continue
        if "recipe" in internal_name.lower() and ("制作书" in zh_name or "卷轴" in zh_name or "recipe" in en_name.lower()):
            continue
        if internal_name.startswith(("seasonal_", "event_", "ability_capture", "ability_lamp", "ability_pluck")):
            continue
        pair_key = (zh_name, en_name)
        if pair_key in seen_pairs and kind != "hero":
            continue
        seen_pairs.add(pair_key)
        entry = {
            "id": item_id,
            "internal_name": internal_name,
            "zh": zh_name,
            "en": en_name,
        }
        if kind == "hero":
            entry["primary_attr"] = z.get("primary_attr")
            entry["complexity"] = z.get("complexity")
        elif kind == "item":
            entry["neutral_tier"] = z.get("neutral_item_tier", -1)
        results.append(entry)
    return results


def extract_chatwheel_phrases(dota_en_txt: str) -> list[dict]:
    phrases = []
    pat = re.compile(r'"(dota_chatwheel_message_[^"]+)"\s+"([^"]+)"')
    for m in pat.finditer(dota_en_txt):
        key, val = m.group(1), clean_str(m.group(2))
        if val and not val.startswith("["):
            phrases.append({"key": key, "en": val})
    return phrases


def main() -> None:
    base = "https://www.dota2.com/datafeed"
    zh_heroes = fetch_json(f"{base}/herolist?language=schinese")["result"]["data"]["heroes"]
    en_heroes = fetch_json(f"{base}/herolist?language=english")["result"]["data"]["heroes"]

    zh_items = fetch_json(f"{base}/itemlist?language=schinese")["result"]["data"]["itemabilities"]
    en_items = fetch_json(f"{base}/itemlist?language=english")["result"]["data"]["itemabilities"]

    zh_abilities = fetch_json(f"{base}/abilitylist?language=schinese")["result"]["data"]["itemabilities"]
    en_abilities = fetch_json(f"{base}/abilitylist?language=english")["result"]["data"]["itemabilities"]

    heroes = align_by_id(zh_heroes, en_heroes, "hero")
    items = align_by_id(zh_items, en_items, "item")
    abilities = align_by_id(zh_abilities, en_abilities, "ability")

    chatwheel = []
    try:
        dota_en_url = "https://raw.githubusercontent.com/SteamDatabase/GameTracking-Dota2/master/game/dota/pak01_dir/resource/localization/dota_english.txt"
        dota_en_txt = fetch_text(dota_en_url)
        chatwheel = extract_chatwheel_phrases(dota_en_txt)
    except Exception as exc:
        print(f"[warn] Could not fetch chatwheel text: {exc}")

    payload = {
        "fetched_at_utc": datetime.now(timezone.utc).isoformat(),
        "sources": [
            "https://www.dota2.com/datafeed/herolist?language=schinese",
            "https://www.dota2.com/datafeed/herolist?language=english",
            "https://www.dota2.com/datafeed/itemlist?language=schinese",
            "https://www.dota2.com/datafeed/itemlist?language=english",
            "https://www.dota2.com/datafeed/abilitylist?language=schinese",
            "https://www.dota2.com/datafeed/abilitylist?language=english",
            "https://raw.githubusercontent.com/SteamDatabase/GameTracking-Dota2/master/game/dota/pak01_dir/resource/localization/dota_english.txt",
        ],
        "counts": {
            "heroes": len(heroes),
            "items": len(items),
            "abilities": len(abilities),
            "chatwheel_en": len(chatwheel),
        },
        "heroes": heroes,
        "items": items,
        "abilities": abilities,
        "chatwheel_en": chatwheel,
    }
    OUT_PATH.write_text(json.dumps(payload, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    print(f"Saved {OUT_PATH} | counts={payload['counts']}")


if __name__ == "__main__":
    main()

