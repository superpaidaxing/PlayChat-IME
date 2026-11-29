"""Stage an offline, independently registered PlayChat IME. Refuse missing or changed inputs."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil

ROOT = Path(__file__).resolve().parents[1]
PROJECT = ROOT.parent
STAGE = ROOT / "playchat/stage/package"
TOOLS = PROJECT / ".toolchains"
LOCKED = {
    "runtime/node.exe": (PROJECT / "app/.build/vendor/node.exe", "247e9693d316da9857e44990e5e11709f596f18112251b8026ec6eed80bdf38a"),
    "model/model.zhen.intgemm.alphas.bin": (PROJECT / "app/model/model.zhen.intgemm.alphas.bin", "38c918fa9f7f5e1f5b36471c12cab112060b7ea68415aa351570740beb60736c"),
    "model/vocab.zhen.spm": (PROJECT / "app/model/vocab.zhen.spm", "dff594318ab7d8b7b60b844ab98ebe6b932ae8045fab15235404c787715965b3"),
    "engine/bergamot-translator.wasm": (PROJECT / "app/engine/bergamot-translator.wasm", "f38ef807636a7c994afedaab7ff8ffe0d590d21897f05139f747b80fd7bbe926"),
    "engine/bergamot-translator.js": (PROJECT / "app/engine/bergamot-translator.js", "972fa0450146fe06f4006a2ba56e8c4834403e27873cfe47fb3ba85aa7b9b082"),
}

def sha(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()

def copy(source, target):
    target = STAGE / target
    target.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(source, target)

parser = argparse.ArgumentParser()
parser.add_argument("--assets-only", action="store_true")
args = parser.parse_args()
# Test runs create mutable dictionaries/logs. Never carry them into a new installer.
if STAGE.is_symlink():
    raise RuntimeError("Package staging directory must not be a symlink")
if STAGE.exists():
    shutil.rmtree(STAGE)
STAGE.mkdir(parents=True, exist_ok=True)
for name, (source, expected) in LOCKED.items():
    if sha(source) != expected:
        raise RuntimeError(f"Unreviewed runtime asset: {name}")
    copy(source, "bin/translator/" + name)
for name in ("worker.mjs", "translation.mjs", "protocol.mjs", "chat_pipeline.mjs", "cloud.mjs", "cloud.json", "migrate_config.mjs",
             "dota_terms.json", "dota_phrases.tsv", "dota_slang.tsv"):
    copy(ROOT / "playchat/translator" / name, "bin/translator/" + name)
# Dota 2 pinyin patch merged into the user's msime.db by the Server (once per version, upgrades included).
copy(ROOT / "playchat/dota/dota_dictionary.tsv", "bin/dota_dictionary.tsv")
for name in ("开启翻译日志.cmd", "关闭翻译日志.cmd", "打开数据目录.cmd", "开启云端翻译.cmd", "关闭云端翻译.cmd", "编辑自定义词表.cmd"):
    copy(ROOT / "playchat/dota" / name, "bin/" + name)

data = ROOT / "playchat/stage/data"
dictionary = json.loads((ROOT / "product-lock.json").read_text())["dictionary"]["assets"]
excluded = {"dict_japanese.dat", "mozc_dictionary_oss_README.txt", "SHA256SUMS.txt"}
for name, expected in dictionary.items():
    if name not in excluded and sha(data / name) != expected:
        raise RuntimeError(f"Dictionary checksum mismatch: {name}")
for source in data.rglob("*"):
    if source.is_file() and source.name not in excluded:
        copy(source, Path("data") / source.relative_to(data))
for name in ("config.toml", "config.default.toml"):
    copy(ROOT / "installer/default_config/config.default.toml", "data/" + name)
for name in ("LICENSE", "THIRD_PARTY_NOTICES.txt"):
    copy(ROOT / name, "licenses/" + name)
copy(ROOT / "playchat/translator/LICENSE", "licenses/TRANSLATOR-MIT.txt")
copy(PROJECT / "app/.build/vendor/NODE-LICENSE.txt", "licenses/NODE-LICENSE.txt")
copy(PROJECT / "tiny-zh-en-20261113/LICENSE-MPL-2.0", "licenses/MOZILLA-MPL-2.0.txt")
copy(PROJECT / "tiny-zh-en-20261113/asset-manifest.json", "licenses/MOZILLA-ASSETS.json")
if (PROJECT / "app/model/metadata.json").is_file():
    copy(PROJECT / "app/model/metadata.json", "licenses/PLAYCHAT-MODEL-METADATA.json")
copy(ROOT / "playchat/使用说明.txt", "使用说明.txt")
copy(TOOLS / "vcredist/u4", "licenses/MSVC-RUNTIME-LICENSE.rtf")
for source in (TOOLS / "vcredist/dll").glob("*.dll_amd64"):
    if source.name.startswith(("msvcp140", "vcruntime140", "concrt140")):
        copy(source, "bin/" + source.name.removesuffix("_amd64"))

notices = """PlayChat IME 0.2.0 beta 11
IME fork: GPL-3.0, based on metasequoiaime/msime-windows at
897b10180b9d086a4cd4b4f08f9a5cdb61a093b4. Corresponding fork source is distributed alongside this installer.
Mozilla Bergamot WASM: MPL-2.0 (binaries unchanged); zh-en offline model fine-tuned from Mozilla MPL-2.0 base-memory checkpoint (MPL-2.0, v4-basemem-dota2-sea, see PLAYCHAT-MODEL-METADATA.json).
Engine source: https://github.com/mozilla/translations/tree/1de4a085d3a7afb625c51a60aabb5ad298e4059f/inference
JS source: https://github.com/mozilla-firefox/firefox/blob/FIREFOX_144_0_RELEASE/toolkit/components/translations/bergamot-translator/bergamot-translator.js
Node.js v22.23.5: https://nodejs.org/dist/v22.23.5/win-x64/node.exe
Optional cloud enhancement: long messages are also sent to the PlayChat relay (MiniMax). Switch off with 关闭云端翻译.cmd.
MSVC app-local runtime 14.44.35211: https://aka.ms/vs/17/release/vc_redist.x64.exe
Redistributable SHA256: cc0ff0eb1dc3f5188ae6300faef32bf5beeba4bdd6e8e445a9184072096b713b
See the accompanying license texts and original IME third-party notices.
The Chinese-only package omits the Japanese dictionary and optional handwriting/voice models.
This fork links Server dependencies statically (dynamic Microsoft CRT only), unlike the upstream
layout described in the inherited notices. Exact dependency sources/ports accompany the source archive.
"""
(STAGE / "licenses/PLAYCHAT-NOTICES.txt").write_text(notices)

if not args.assets_only:
    build = ROOT / "playchat/build-server-win/bin"
    for name in ("MetasequoiaImeServer", "MetasequoiaImeSettings", "MetasequoiaImeDictionaryReplay",
                 "MetasequoiaImeDictionaryBuild", "MetasequoiaImeEmojiPanel", "MetasequoiaImeKeyboardPanel"):
        source = build / (name + ".exe")
        if not source.is_file():
            raise RuntimeError(f"Build incomplete: {name}")
        copy(source, "bin/" + name.replace("Metasequoia", "PlayChat", 1) + ".exe")
    for folder in ("assets", "dict"):
        for source in (build / folder).rglob("*"):
            if source.is_file():
                copy(source, Path("bin") / folder / source.relative_to(build / folder))
    for arch, folder in (("64", "build-tip-win64"), ("32", "build-tip-win32")):
        copy(PROJECT / folder / "MetasequoiaImeTsf.dll", f"tip{arch}/PlayChatImeTsf.dll")
    manifest = [{"file": str(p.relative_to(STAGE)), "bytes": p.stat().st_size, "sha256": sha(p)}
                for p in sorted(STAGE.rglob("*")) if p.is_file() and p.name != "manifest.json"]
    (STAGE / "manifest.json").write_text(json.dumps(manifest, ensure_ascii=False, indent=2))
    print("Complete package:", len(manifest), "files;", sum(p["bytes"] for p in manifest), "bytes")
else:
    print("Pinned offline runtime, Chinese dictionaries, licenses and app-local CRT staged; product binaries still required")
