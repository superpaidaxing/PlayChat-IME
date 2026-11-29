"""Exercise a real Windows Server process and the native pipe probe in a disposable Wine prefix."""
import argparse
import os
import re
from pathlib import Path
import statistics
import subprocess
import sys
import threading
import time

parser = argparse.ArgumentParser()
parser.add_argument("--server", required=True, type=Path)
parser.add_argument("--probe", required=True, type=Path)
parser.add_argument("--data", required=True, type=Path)
parser.add_argument("--log", required=True, type=Path)
parser.add_argument("--tactical-only", action="store_true")
parser.add_argument("--scenario", choices=("teamfight-gate", "roshan-trade", "revised-draft", "resume-pinyin", "escape-pinyin"))
parser.add_argument("--verify-sentence-trace", choices=("tactical", "model"))
args = parser.parse_args()
assert "wine-ime" in os.environ.get("WINEPREFIX", ""), "Use the disposable project Wine prefix"
env = os.environ.copy()
env["PLAYCHAT_IME_DATA_DIR"] = "Z:" + str(args.data.resolve()).replace("/", "\\")
env["PLAYCHAT_IME_CONFIG_DIR"] = env["PLAYCHAT_IME_DATA_DIR"]
env["WINEDLLOVERRIDES"] = "msvcp140,msvcp140_1,msvcp140_2,msvcp140_atomic_wait,msvcp140_codecvt_ids,vcruntime140,vcruntime140_1,vcruntime140_threads,concrt140=n,b"
server = None
stop = threading.Event()
peak = {"server": 0, "node": 0, "combined": 0}

def sample_memory():
    # Linux RSS of Wine PE processes is a reference measurement, not native Windows working set.
    wanted = {args.server.name.lower(): "server", "node.exe": "node"}
    while not stop.is_set():
        current = {"server": 0, "node": 0}
        for directory in Path("/proc").glob("[0-9]*"):
            try:
                first = (directory / "cmdline").read_bytes().split(b"\0", 1)[0].decode(errors="replace")
                kind = wanted.get(first.strip('"').replace("\\", "/").rsplit("/", 1)[-1].lower())
                if kind:
                    for line in (directory / "status").read_text().splitlines():
                        if line.startswith("VmRSS:"):
                            current[kind] += int(line.split()[1])
                            break
            except (OSError, ValueError):
                continue
        for kind in current:
            peak[kind] = max(peak[kind], current[kind])
        peak["combined"] = max(peak["combined"], sum(current.values()))
        stop.wait(0.1)

def verify_sentence_trace(log_offsets):
    pattern = re.compile(
        r"\[playchat-timing\] side=server stage=([\w-]+) client=(\d+) epoch=(\d+) "
        r"key=(\d+) sentence=(\d+) qpc=(\d+)"
    )
    built = re.compile(r"stage=candidate-built client=(\d+) epoch=(\d+) key=(\d+) page=(\d+) qpc=(\d+)")
    published = re.compile(r"stage=candidate-published page=(\d+) qpc=(\d+)")
    latencies = []
    for path in (args.data / "logs").glob("*-server-*.log"):
        with path.open("rb") as log:
            header = log.readline().decode("utf-8-sig")
            log.seek(log_offsets.get(path, 0))
            transcript = log.read().decode("utf-8-sig")
        frequency = re.search(r"qpc_hz=(\d+)", header)
        if not frequency:
            continue
        traces = {}
        for stage, client, epoch, key, sentence, qpc in pattern.findall(transcript):
            traces.setdefault((client, epoch, sentence), {})[stage] = (int(key), int(qpc))
        pages = {page: int(qpc) for page, qpc in published.findall(transcript)}
        candidate_keys = {
            (client, epoch)
            for client, epoch, key, page, qpc in built.findall(transcript)
            if int(key) > 0 and page in pages and 0 < pages[page] <= int(qpc)
        }
        names = ("enter", args.verify_sentence_trace, "delivery-begin", "reply-sent")
        for (client, epoch, sentence), stages in traces.items():
            if sentence != "0" and (client, epoch) in candidate_keys and all(name in stages for name in names):
                enter, routed, delivery, sent = [stages[name] for name in names]
                if enter[0] > 0 and 0 < enter[1] <= routed[1] <= delivery[1] <= sent[1]:
                    latencies.append((sent[1] - enter[1]) * 1000 / int(frequency[1]))
    if not latencies:
        raise RuntimeError("Missing correlated candidate, Enter, dispatch, and reply timestamps")
    print(f"Verified {args.verify_sentence_trace} timing correlation in {len(latencies)} request(s), "
          f"Server Enter to reply median {statistics.median(latencies):.3f} ms, max {max(latencies):.3f} ms",
          flush=True)


sampler = threading.Thread(target=sample_memory, daemon=True)
sampler.start()
try:
    log_offsets = {
        path: path.stat().st_size for path in (args.data / "logs").glob("*-server-*.log")
    } if args.verify_sentence_trace else {}
    with args.log.open("w") as log:
        server = subprocess.Popen(["/usr/lib/wine/wine", str(args.server.resolve()),
                                   "--watchdog-managed", "--pipe-probe"],
                                  cwd=args.server.resolve().parent, env=env,
                                  stdout=log, stderr=subprocess.STDOUT)
        command = ["/usr/lib/wine/wine", str(args.probe.resolve())]
        if args.tactical_only:
            command.append("--tactical-only")
        elif args.scenario:
            command.append("--" + args.scenario)
        result = subprocess.run(command, env=env, timeout=60)
        print("Native IPC probe exit:", result.returncode, flush=True)
        if server.poll() is not None:
            print("Server exited unexpectedly:", server.returncode, flush=True)
            sys.exit(2)
        if result.returncode == 0 and args.verify_sentence_trace:
            verify_sentence_trace(log_offsets)
        sys.exit(result.returncode)
finally:
    stop.set()
    sampler.join(timeout=2)
    print("Wine/Linux RSS reference, peak KiB:", peak, flush=True)
    subprocess.run(["/usr/lib/wine/wineserver64", "-k"], check=False)
    if server is not None:
        server.wait(timeout=10)
