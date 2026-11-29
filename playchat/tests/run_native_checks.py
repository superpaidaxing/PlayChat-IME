"""Run actual Windows binaries in the caller's isolated Wine environment."""
import os
from pathlib import Path
import subprocess

assert "wine-ime" in os.environ.get("WINEPREFIX", "")
root = Path(__file__).resolve().parents[2]
checks = [
    "build-bridge-test/test_windows_ipc_contract.exe",
    "build-bridge-x86-test/test_windows_ipc_contract.exe",
    "build-bridge-test/test_profile_cleanup.exe",
    "build-bridge-test/test_offline_network.exe",
    "build-bridge-test/test_local_translator.exe",
    "build-bridge-test/wine_registration_env.exe",
]
for check in checks:
    print("Running:", check, flush=True)
    subprocess.run(["/usr/lib/wine/wine", str(root / "playchat" / check)], check=True)
print("PASS:", len(checks), "native checks; Wine registration result is an environment diagnostic, not a successful profile registration", flush=True)
