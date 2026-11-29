"""Fetch the reviewed dictionary bytes and stage the original offline pinyin resources."""
import hashlib
import json
from pathlib import Path
import shutil
import urllib.request

ROOT = Path(__file__).resolve().parents[1]
DATA = ROOT / "playchat/stage/data"
DATA.mkdir(parents=True, exist_ok=True)
lock = json.loads((ROOT / "product-lock.json").read_text())["dictionary"]
for name, expected in lock["assets"].items():
    target = DATA / name
    if target.exists() and hashlib.file_digest(target.open("rb"), "sha256").hexdigest() == expected:
        print("verified", name, target.stat().st_size, flush=True)
        continue
    url = f"https://github.com/{lock['repository']}/releases/download/{lock['tag']}/{name}"
    incoming = target.with_suffix(target.suffix + ".incoming")
    with urllib.request.urlopen(url, timeout=60) as response, incoming.open("wb") as output:
        shutil.copyfileobj(response, output, 1024 * 1024)
    actual = hashlib.file_digest(incoming.open("rb"), "sha256").hexdigest()
    if actual != expected:
        incoming.unlink()
        raise RuntimeError(f"Dictionary checksum mismatch: {name}")
    incoming.replace(target)
    print("downloaded+verified", name, target.stat().st_size, flush=True)
shutil.copytree(ROOT / "engine/helpcode/helpcodes", DATA / "helpcodes", dirs_exist_ok=True)
shutil.copytree(ROOT / "server/assets/tables", DATA, dirs_exist_ok=True)
shutil.copytree(ROOT / "server/assets/settings", DATA / "assets/settings", dirs_exist_ok=True)
(DATA / "radical").mkdir(exist_ok=True)
shutil.copy2(ROOT / "engine/radical/decomposition.txt", DATA / "radical")
shutil.copy2(ROOT / "installer/default_config/config.default.toml", DATA / "config.toml")
shutil.copy2(ROOT / "installer/default_config/config.default.toml", DATA / "config.default.toml")
print("Offline data staged:", DATA)
