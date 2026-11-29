"""Run a console verification and close only this test's Wine prefix afterward."""
import os
import subprocess
import sys

try:
    command = sys.argv[2:] if sys.argv[1] == "--command" else [os.getenv("PLAYCHAT_WINE_LOADER", "/usr/lib/wine/wine"), *sys.argv[1:]]
    result = subprocess.run(command)
    print("Native test exit code:", result.returncode, flush=True)
finally:
    subprocess.run(["/usr/lib/wine/wineserver64", "-k"], check=False)
sys.exit(result.returncode)
