"""Exercise normal exit and abrupt process exit with the compiled history_regression binary."""
import subprocess
import sys
import tempfile
from pathlib import Path

executable = str(Path(sys.argv[1]).resolve())
with tempfile.TemporaryDirectory(prefix="mesh-history-") as directory:
    for mode in ("seed", "crash"):
        config = str(Path(directory) / mode / "app.conf")
        for phase in (mode, "verify"):
            subprocess.run([executable, config, phase], check=True, timeout=30)
        print(f"PASS history {mode}: restore, replay deduplication, read flags, status, retention, isolation, corruption, I/O retry")
    for phases in (("clear_seed", "clear_verify"), ("clear_empty", "verify_empty")):
        config = str(Path(directory) / phases[0] / "app.conf")
        for phase in phases:
            subprocess.run([executable, config, phase], check=True, timeout=30)
        print(f"PASS history {phases[0]}: scoped clear, pending sends, new arrivals, offline clear, persistence")
