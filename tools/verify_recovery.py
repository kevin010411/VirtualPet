"""Run independent checks under one Windows wall-clock budget."""
import argparse
import json
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from profile_size_report import default_platformio, repo_root

ROOT = repo_root()
PY = [sys.executable, "-B"]
BUDGET = 580


def run_one(name, args, folder, deadline):
    remaining = deadline - time.monotonic()
    if remaining < 1:
        return "skipped"
    start = time.monotonic()
    with (folder / (name + ".log")).open("w", encoding="utf8") as log:
        print(name, subprocess.list2cmdline(args), flush=True)
        child = subprocess.Popen(args, cwd=ROOT, stdout=log, stderr=subprocess.STDOUT)
        try:
            status = "fail" if child.wait(timeout=remaining) else "pass"
        except subprocess.TimeoutExpired:
            subprocess.run(["taskkill", "/PID", str(child.pid), "/T", "/F"], timeout=10, check=True)
            status = "timeout"
    print(name, status, round(time.monotonic() - start, 2), flush=True)
    return status


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--card", action="store_true", help="Only card recovery and input latency checks")
    card = parser.parse_args().card
    start = time.monotonic()
    output = ROOT / ".pio/verify"
    output.mkdir(parents=True, exist_ok=True)
    folder = Path(tempfile.mkdtemp(prefix="accept-", dir=output))
    print(folder, flush=True)
    results = {}

    def check(name, *args):
        status = run_one(name, list(args), folder, start + BUDGET)
        results[name] = status
        return status == "pass"

    def host():
        if card:
            return check("input", *PY, "tools/verify.py", "-Feature", "button-input",
                         "-Feature", "instruction-response", "-Tooling")
        check("storage", *PY, "test/fault_injection/run.py", "storage", "shop-storage", "timing", "panel")
        check("host", *PY, "tools/verify.py", "-Core", "-Drivers", "-Tooling")

    def probes():
        for case in ("mount_tap", "remove", "absent", "slow", "stack", "dma", "burst", "stuck", "flip", "token", "boot"):
            check(case, *PY, "tools/recovery_probe.py", case)

    with ThreadPoolExecutor(max_workers=3) as pool:
        host_run = pool.submit(host)
        ready = check("board", default_platformio(), "run", "-j", "8", "-e", "project_38")
        if card:
            if ready:
                jobs = [pool.submit(check, case, *PY, "tools/recovery_probe.py", case)
                        for case in ("mount_tap", "remove", "absent", "slow")]
                for job in jobs:
                    job.result()
        else:
            if ready:
                simulation = pool.submit(probes)
            check("size", *PY, "tools/verify.py", "-Size")
            check("gd32", *PY, "tools/product_sizes.py", "gd32")
            check("performance", *PY, "tools/verify.py", "-Performance")
            for profile in ("base", "capture_game", "story_editor", "shop+collection_catalog",
                            "sequence_audio+instruction_response"):
                check(profile, *PY, "tools/product_sizes.py", profile)
        host_run.result()
        if ready and not card:
            simulation.result()
    summary = json.dumps(dict(checks=results, seconds=round(time.monotonic() - start, 2)), indent=2)
    (folder / "report.json").write_text(summary)
    print(summary)
    return int(any(value != "pass" for value in results.values()))


if __name__ == "__main__":
    sys.exit(main())
