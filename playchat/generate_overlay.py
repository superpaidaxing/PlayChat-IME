"""Present the checked-out Windows source with Windows filename casing semantics to clang."""
import json
from pathlib import Path

root = Path(__file__).resolve().parents[1]
files = [p for base in ("windows", "server", "engine", "ui", "log")
         for p in (root / base).rglob("*")
         if p.is_file() and p.suffix.lower() in (".h", ".hpp", ".inc")
         and not any(part.startswith("build") or part == "vcpkg_installed" for part in p.parts)]
overlay = {"version": 0, "case-sensitive": False,
           "roots": [{"type": "file", "name": str(p), "external-contents": str(p)} for p in files]}
(root / "playchat/windows-case-overlay.json").write_text(json.dumps(overlay))
print("Windows filename overlay:", len(files), "headers")
