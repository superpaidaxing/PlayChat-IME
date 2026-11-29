"""Create a credential-free source bundle, including vendored sources and pinned packaging inputs."""
from pathlib import Path
import hashlib
import io
import json
import subprocess
import tarfile

ROOT = Path(__file__).resolve().parents[1]
PROJECT = ROOT.parent
PREFIX = Path("PlayChat-IME-0.2.0-beta.11-source")
output = PROJECT / "downloads" / (PREFIX.name + ".tar.gz")
entries = {}

def add(source, relative):
    source = Path(source)
    if source.is_file():
        entries[str(PREFIX / relative)] = source

def tree(source, relative, skip=()):
    for file in sorted(source.rglob("*")):
        parts = file.relative_to(source).parts
        if any(p == ".git" or p in skip for p in parts):
            continue
        add(file, Path(relative) / file.relative_to(source))

add(PROJECT / "PlayChat输入法试用_0.2.md", Path("PlayChat输入法试用_0.2.md"))

files = subprocess.check_output(["git", "ls-files", "--cached", "--others", "--exclude-standard", "-z"], cwd=ROOT).decode().split("\0")
# The relay token ships only inside the installer; the source bundle gets a placeholder.
CLOUD_CONFIG = "playchat/translator/cloud.json"
for name in files:
    if name and name != CLOUD_CONFIG:
        add(ROOT / name, Path("integrated-ime") / name)
for name in ("opencc", "cpp-pinyin"):
    tree(ROOT / "vendor" / name, Path("integrated-ime/vendor") / name,
         skip=("build", "__pycache__"))

# Preserve the existing packaging inputs' relative paths; no popup executable is included.
for name in ("node.exe", "NODE-LICENSE.txt"):
    add(PROJECT / "app/.build/vendor" / name, Path("app/.build/vendor") / name)
for name in ("model/model.zhen.intgemm.alphas.bin", "model/vocab.zhen.spm",
             "model/metadata.json", "model/packaging-lock.json",
             "engine/bergamot-translator.js", "engine/bergamot-translator.wasm"):
    add(PROJECT / "app" / name, Path("app") / name)
for name in ("LICENSE-MPL-2.0", "asset-manifest.json"):
    add(PROJECT / "tiny-zh-en-20261113" / name, Path("tiny-zh-en-20261113") / name)
for name in ("headers", "cmake"):
    tree(PROJECT / ".toolchains" / name, Path(".toolchains") / name)
add(PROJECT / ".toolchains/vcredist/u4", Path(".toolchains/vcredist/u4"))
for file in (PROJECT / ".toolchains/vcredist/dll").glob("*.dll_amd64"):
    add(file, Path(".toolchains/vcredist/dll") / file.name)

vcpkg = PROJECT / ".toolchains/vcpkg"
for name in ("ports", "scripts", "triplets"):
    tree(vcpkg / name, Path(".toolchains/vcpkg") / name)
for name in ("LICENSE.txt", "NOTICE.txt", "bootstrap-vcpkg.sh", "bootstrap-vcpkg.bat", "vcpkg.json"):
    add(vcpkg / name, Path(".toolchains/vcpkg") / name)
sources = []
for file in sorted((vcpkg / "downloads").iterdir()):
    if file.is_file() and (file.name.endswith((".tar.gz", ".tar.xz", ".patch"))):
        if file.name.startswith(("cmake-", "patchelf-", "meson-", "automake-")):
            continue  # host build tools, not linked product dependencies
        add(file, Path("dependency-sources") / file.name)
        with file.open("rb") as stream:
            digest = hashlib.file_digest(stream, "sha256").hexdigest()
        sources.append({"file": file.name, "sha256": digest, "bytes": file.stat().st_size})

for name in entries:
    if any(part in (".env", ".secrets", "rclone.conf", "token.json", ".git") for part in Path(name).parts):
        raise RuntimeError("Sensitive path in source bundle")
output.parent.mkdir(exist_ok=True)
with tarfile.open(output, "w:gz", compresslevel=3, dereference=True) as archive:
    for relative, source in sorted(entries.items()):
        archive.add(source, arcname=relative, recursive=False)
    raw = json.dumps(sources, indent=2).encode()
    info = tarfile.TarInfo(str(PREFIX / "dependency-sources/SHA256.json"))
    info.size = len(raw)
    info.mode = 0o644
    archive.addfile(info, io.BytesIO(raw))
    placeholder = json.dumps({"enabled": False, "endpoint": "", "token": "", "ca": "", "budgetMs": 2500,
                              "note": "Relay token removed from the source bundle; cloud stays off."}, indent=1).encode()
    info = tarfile.TarInfo(str(PREFIX / "integrated-ime" / CLOUD_CONFIG))
    info.size = len(placeholder)
    info.mode = 0o644
    archive.addfile(info, io.BytesIO(placeholder))
print(output, output.stat().st_size, "bytes;", len(entries), "files;", len(sources), "dependency archives/patches")
