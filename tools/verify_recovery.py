"""Bounded Windows acceptance run. Timeouts fail the run, including child builds."""
import json
import subprocess
import sys
import time
from pathlib import Path

from profile_size_report import default_platformio, repo_root

ROOT = repo_root()


def main():
    deadline = time.monotonic() + 580
    failures = []
    python = [sys.executable, "-B"]
    commands = [
        [default_platformio(), "run", "-j", "8", "-e", "project_38"],
        python + ["test/fault_injection/run.py", "storage", "shop-storage"],
        python + ["tools/verify.py", "-Core", "-Drivers", "-Tooling", "-Size"],
        python + ["tools/recovery_probe.py"],
        python + ["tools/verify.py", "-Performance"],
    ]
    for args in commands:
        remaining = deadline - time.monotonic()
        if remaining < 1:
            raise SystemExit("Time budget exhausted, checks incomplete")
        print(subprocess.list2cmdline(args), flush=True)
        child = subprocess.Popen(args, cwd=ROOT)
        try:
            code = child.wait(timeout=remaining)
        except subprocess.TimeoutExpired:
            subprocess.run(["taskkill", "/PID", str(child.pid), "/T", "/F"], timeout=10, check=True)
            raise SystemExit("Timed out, checks incomplete")
        if code:
            failures.append(subprocess.list2cmdline(args))
            if args == commands[0]:
                break  # Never accept a stale ELF.
    print(json.dumps({"failed": failures, "seconds": round(time.monotonic() - deadline + 580, 2)}))
    return int(bool(failures))


if __name__ == "__main__":
    sys.exit(main())
