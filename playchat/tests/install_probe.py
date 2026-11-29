"""Install/uninstall the exact beta in an isolated Wine prefix; never use a desktop user's registry."""
import getpass
import argparse
import hashlib
import json
import os
import re
from pathlib import Path
import subprocess

parser = argparse.ArgumentParser()
parser.add_argument("installer", type=Path)
parser.add_argument("--wine-payload-only", action="store_true",
                    help="Wine does not implement RegisterProfile; ignore only its registration dialogs and verify payload/uninstall, not IME registration")
args = parser.parse_args()
prefix = Path(os.environ["WINEPREFIX"])
assert "wine-ime" in prefix.name and prefix.is_dir(), "Disposable test prefix required"
wine = "/usr/lib/wine/wine"
root = Path(__file__).resolve().parents[2]
installed = prefix / "drive_c/PlayChat-IME-Test"
data_root = prefix / "drive_c/users" / getpass.getuser() / "AppData/Local/PlayChatIME/data"
own = "{adf79c1c-4bfb-52eb-9636-606978b96b31}"
original = "{E3062E9A-D834-4637-8958-ED8CFA427D01}"
own_profile = "0804:" + own + "{9856b2e5-8d1e-58b3-9c7b-2757158eb039}"
old_profile = "0804:" + original + "{4D59B1B4-D503-44AE-9259-BAD9BB2778AB}"
language = r"HKCU\Control Panel\International\User Profile\zh-Hans-CN"

def run(*command, check=True, timeout=60):
    result = subprocess.run([wine, *command], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=timeout)
    text = result.stdout.decode("utf-8", errors="replace")
    if text.strip():
        print(text, flush=True)
    if check and result.returncode:
        raise RuntimeError(f"Windows command failed with exit {result.returncode}: {command[0]}")
    return result

def sha(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()

def install_payload_in_wine():
    # The released installer remains strict. Only this isolated Xvfb test acknowledges Wine's
    # missing TSF implementation. Registration is explicitly excluded from this test's result.
    process = subprocess.Popen([wine, str(args.installer.resolve()), "/VERYSILENT", "/LANG=english",
                                "/NORESTART", "/SP-", "/DIR=C:\\PlayChat-IME-Test",
                                "/LOG=C:\\PlayChat-payload-install.log"])
    helper = subprocess.Popen([wine, str(root / "playchat/build-bridge-test/wine_registration_dialog.exe")])
    try:
        assert helper.wait(timeout=100) == 0, "Known Wine registration dialogs were not acknowledged"
        assert process.wait(timeout=30) == 0, "Payload-only installation failed"
    finally:
        if helper.poll() is None:
            helper.kill()
        if process.poll() is None:
            process.kill()
    print("Payload-only installation completed; actual input-method registration was NOT verified", flush=True)
    return process

try:
    # Reinstallation intentionally preserves learned dictionaries and user configuration.
    preserved_data = {str(p.relative_to(data_root)): sha(p) for p in data_root.rglob("*") if p.is_file()}
    run("reg", "add", "HKCR\\CLSID\\" + original, "/v", "PlayChatTestMarker", "/d", "preserve", "/f", "/reg:64")
    run("reg", "add", language, "/v", old_profile, "/t", "REG_DWORD", "/d", "2", "/f")
    result = install_payload_in_wine() if args.wine_payload_only else run(
        str(args.installer.resolve()), "/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART",
        "/SP-", "/DIR=C:\\PlayChat-IME-Test", "/LOG=C:\\PlayChat-install.log", timeout=120)
    print("Installer native exit:", result.returncode, flush=True)
    assert installed.is_dir(), "Installer created no product directory"
    manifest = json.loads((installed / "manifest.json").read_text())
    for item in manifest:
        name = Path(item["file"])
        target = data_root / Path(*name.parts[1:]) if name.parts[0] == "data" else (
            installed / Path(*name.parts[1:]) if name.parts[0] == "bin" else installed / name)
        expected = preserved_data.get(str(Path(*name.parts[1:])), item["sha256"]) if name.parts[0] == "data" else item["sha256"]
        assert sha(target) == expected, f"Installed bytes differ: {name}"
    print("PASS: installed product files match the build manifest; pre-existing user data is preserved", flush=True)
    if not args.wine_payload_only:
        for view in ("64", "32"):
            run("reg", "query", "HKCR\\CLSID\\" + own + "\\InprocServer32", "/ve", "/reg:" + view)
    profile_key = "HKLM\\SOFTWARE\\Microsoft\\CTF\\TIP\\" + own + "\\LanguageProfile\\0x00000804\\{9856b2e5-8d1e-58b3-9c7b-2757158eb039}"
    if not args.wine_payload_only:
        run("reg", "query", profile_key, "/reg:64")
    listed = run("reg", "query", language, "/v", own_profile, check=False)
    print("Wine user keyboard-list availability:", listed.returncode == 0, flush=True)
    probe_command = ["python3", str(root / "playchat/tests/run_server_probe.py"),
                     "--server", str(installed / "PlayChatImeServer.exe"),
                     "--probe", str(root / "playchat/build-pipe-probe/msime-ipc-probe.exe"),
                     "--data", str(data_root)]
    runtime = installed / "translator/runtime/node.exe"
    withheld_runtime = runtime.with_suffix(".withheld")
    assert not withheld_runtime.exists()
    runtime.rename(withheld_runtime)
    try:
        subprocess.run(probe_command + ["--tactical-only", "--log", str(root / "playchat/tactical-server.log")],
                       check=True, timeout=80)
        subprocess.run(probe_command + ["--scenario", "teamfight-gate", "--log",
                                        str(root / "playchat/teamfight-server.log")],
                       check=True, timeout=80)
        subprocess.run(probe_command + ["--scenario", "roshan-trade", "--log",
                                        str(root / "playchat/roshan-server.log")],
                       check=True, timeout=80)
    finally:
        withheld_runtime.rename(runtime)
    subprocess.run(probe_command + ["--log", str(root / "playchat/installed-server.log")],
                   check=True, timeout=80)
    # Seed an entry if Wine lacks InstallLayoutOrTip; this verifies removal, not Windows keyboard-list creation.
    run("reg", "add", language, "/v", own_profile, "/t", "REG_DWORD", "/d", "3", "/f")
    registration = run("reg", "query", r"HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\{2EB581A1-B580-56C0-9EA5-5EA89FC5F0B9}_is1",
                       "/v", "UninstallString", "/reg:64")
    match = re.search(r'REG_SZ\s+"([^"]+)"', registration.stdout.decode(errors="replace"))
    assert match, "Installer recorded no uninstaller"
    uninstaller_name = match.group(1).rsplit("\\", 1)[-1]
    assert re.fullmatch(r"unins[0-9]+\.exe", uninstaller_name), uninstaller_name
    run(str(installed / uninstaller_name), "/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART", "/LOG=C:\\PlayChat-uninstall.log", timeout=90)
    for view in ("64", "32"):
        assert run("reg", "query", "HKCR\\CLSID\\" + own, "/reg:" + view, check=False).returncode != 0
    assert run("reg", "query", language, "/v", own_profile, check=False).returncode != 0
    run("reg", "query", "HKCR\\CLSID\\" + original, "/v", "PlayChatTestMarker", "/reg:64")
    run("reg", "query", language, "/v", old_profile)
    assert data_root.is_dir(), "Uninstall unexpectedly removed user data"
    assert not (installed / "PlayChatImeServer.exe").exists()
    print("PASS: exact installer payload, real offline model pipeline, independent uninstall and retained user data", flush=True)
    if args.wine_payload_only:
        print("NOT VERIFIED: TSF registration/profile activation (Wine RegisterProfile is unimplemented), native Windows host and Dota 2", flush=True)
finally:
    subprocess.run(["/usr/lib/wine/wineserver64", "-k"], check=False)
