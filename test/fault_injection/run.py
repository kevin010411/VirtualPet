"""Run opt-in firmware stress tests on Windows. Build failures also return nonzero."""

from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / ".pio" / "fault_injection"
CASES = {
    "panel": ["-DC8_FIXED_PANEL", "-Itest/fixed_panel",
              "test/fault_injection/panel.cpp", "src/platform/FixedPanel.cpp"],
    "game": None,
}


def probe(name, sources):
    if sources is None:
        # Use exactly the existing event-recovery fixture, flags and source list.
        build = ["pwsh", "-NoProfile", "-NonInteractive", "-File",
                 "test/game_startup/run_host_test.ps1", "-EventLinks", "-EnableAppearanceSelection"]
        command = [ROOT / ".pio/game_startup/event_recovery_appearance_host.exe", "--faults"]
    else:
        binary = OUT / (name + ".exe")
        build = ["g++", "-std=c++17", "-O1", *sources, "-Iinclude", "-o", binary]
        command = [binary]
    print(f"=== {name} ===", flush=True)
    subprocess.run(build, cwd=ROOT, check=True)
    return subprocess.run(command, cwd=ROOT, timeout=10).returncode


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    failures = []
    selected = {}
    for group in sys.argv[1:] or CASES:
        if group in CASES:
            selected[group] = CASES[group]
        else:
            sys.exit("Choose from " + ", ".join(CASES))
    for name, sources in selected.items():
        try:
            code = probe(name, sources)
            if code:
                failures.append(f"{name} (exit {code})")
        except subprocess.TimeoutExpired:
            failures.append(f"{name} (timeout 10s)")
        except (subprocess.CalledProcessError, OSError) as exc:
            failures.append(f"{name} (build/runner error: {exc})")
    if failures:
        print("Investigate: " + ", ".join(failures))
    print(f"{len(selected) - len(failures)}/{len(selected)} fault probes passed")
    return int(bool(failures))


if __name__ == "__main__":
    sys.exit(main())
