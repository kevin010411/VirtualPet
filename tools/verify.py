"""Local firmware checks. Run through tools/verify.ps1 with the paired Web environment."""

import argparse
import json
import os
import re
import subprocess
import sys
import tempfile
import time
import traceback
import zipfile
from pathlib import Path

from profile_size_report import repo_root

ROOT = repo_root()
WEB = ROOT.parent.parent / "web"
PS = ["pwsh", "-NoProfile", "-NonInteractive", "-File"]
HOST = "test/run_host_tests.ps1"
CONTRACT = (
    "runtime-table",
    "animation",
    "custom-layout",
    "layout-media",
    "instruction-response",
    "collection",
    "collection-cards",
    "event-links",
    "capture",
    "guess",
    "project-menus",
    "shop",
    "sequence-audio",
)
CHECKS = ("core", "contract", "drivers", "size", "matrix", "performance", "tooling")
PROFILE_FEATURES = {
    "sequence-audio": "sequence_audio",
    "capture": "capture_game",
    "guess": "guess_game",
    "project-menus": "menus",
    "instruction-response": "instruction_response",
    "collection": "collection_catalog",
    "shop": "shop",
}
IMPACT = {
    "button": ("button-input", "instruction-response", "startup"),
    "audio": ("sequence-audio", "animation"),
    "shop": ("shop", "transactions"),
    "capture": ("capture", "button-input"),
    "guess": ("guess", "button-input"),
    "collection": ("collection", "collection-cards", "shop", "capture", "guess"),
    "instruction": ("instruction-response", "button-input"),
    "menu": ("project-menus", "button-input"),
    "display|renderer|panel|st7735|tft|animation": (
        "fixed-panel",
        "startup-error-rendering",
        "animation",
        "layout-media",
    ),
    "rtc|power": ("rtc-clock", "rtc-power", "startup"),
    "petstat|petbehavior|petday": ("pet-behavior", "stat-event-rules", "runtime-table"),
    "storage|save|persist": ("storage-sd", "pet-persistence", "startup"),
    "runtime|profile|bundle": ("core", "contract"),
}


def changed(base):
    def paths(*args):
        raw = subprocess.check_output(["git", "-c", "core.safecrlf=false", *args, "-z"], cwd=ROOT)
        return set(raw.decode().split("\0")) - {""}

    return paths("diff", "--no-renames", "--name-only", base) | paths(
        "ls-files", "--others", "--exclude-standard"
    )


def select(paths):
    plan = set()
    for filename in paths:
        path = filename.lower()
        if path.endswith(".md"):
            continue
        if path in ("tools/verify_render.py", "test/verification/render.json"):
            plan.add("performance")
        if path in ("tools/verify_size.py", "test/verification/core.ini.example"):
            plan.add("size")
        if path == "docs/c8-pair-sizes.csv":
            plan.add("matrix")
        if path.startswith(("tools/verify", "test/verification", "docs/c8-pair")):
            plan.add("tooling")
            continue
        if path in ("tools/sd_build.py", "tools/sd_sector_crc.inc", "tools/recovery_probe.py"):
            plan.update(("drivers", "size", "performance", "tooling"))
            continue
        if path == "tools/product_sizes.py":
            plan.update(("size", "tooling"))
            continue
        if path.startswith(("tools/c8_build", "test/c8_build")):
            plan.update(("drivers", "size"))
            continue
        hits = {case for pattern, cases in IMPACT.items() if re.search(pattern, path) for case in cases}
        plan.update(hits or ("core", "contract"))
        if path.startswith(("include/", "src/", "lib/", "platformio")):
            plan.add("size")
    return sorted(plan)


class Verification:
    def __init__(self, features):
        self.features = features
        self.output = ROOT / ".pio/verify"
        self.output.mkdir(parents=True, exist_ok=True)
        self.folder = Path(tempfile.mkdtemp(prefix="run-", dir=self.output))
        self.preflight = False

    def command(self, args, cwd=ROOT, **env):
        with self.log.open("a", encoding="utf8") as log:
            print(subprocess.list2cmdline(args), file=log, flush=True)
            subprocess.run(
                args, cwd=cwd, stdout=log, stderr=subprocess.STDOUT, env={**os.environ, **env}, check=True
            )

    def web_command(self, module, *args, **env):
        if not self.preflight:
            self.command([*PS, "scripts/preflight.ps1", "-BackendOnly"], cwd=WEB)
            self.preflight = True
        self.command(
            [sys.executable, "-B", "-m", module, *args],
            cwd=WEB,
            APP_ENV="testing",
            TEMP=str(self.folder),
            TMP=str(self.folder),
            APP_DATA_DIR=str(self.folder),
            **env,
        )

    def host_options(self, case):
        generated = {
            "runtime-table": ("runtime_table_v8_test", "applied_screen_layout"),
            "custom-layout": ("custom_layout",),
            "layout-media": ("layout_media",),
        }
        for name in generated.get(case, ()):
            self.web_command(f"scripts.generate_{name}_fixtures")
        target = self.folder / case
        if case == "instruction-response":
            self.web_command("scripts.generate_instruction_response_fixtures", "--output", target / "valid")
            return [{"FixtureRoot": target / "valid", "FixtureKind": "standalone"}]
        if case == "collection":
            self.web_command("scripts.generate_collection_catalog_fixtures", "--output", target)
            return [{"FixtureRoot": target}]
        if case == "shop":
            self.web_command(
                "unittest",
                "tests.pet_editor.test_shop.ShopTests."
                "test_sd_export_carries_shop_commands_native_art_and_transactions",
                DREAMOLI_SHOP_TEST_FIXTURE=str(target),
            )
            cards = []
            for kind in ("single", "list"):
                card = target / kind / "card"
                with zipfile.ZipFile(card.parent / "sd-card.zip") as bundle:
                    bundle.extractall(card)
                cards.append({"FixtureRoot": card})
            return cards
        if case == "event-links":
            cases = ("choice", "startup-links")
            for name in cases:
                self.web_command("scripts.generate_firmware_integration_fixtures", name, target / name)
            return [{"FixtureRoot": target / name} for name in cases]
        if case in ("capture", "project-menus"):
            self.web_command("scripts.generate_firmware_integration_fixtures", case, target)
        elif case in ("collection-cards", "guess"):
            mode = "--cards" if case == "collection-cards" else "--guess-game"
            self.web_command("scripts.generate_collection_catalog_fixtures", mode, "--output", target)
        elif case == "sequence-audio":
            self.web_command("scripts.generate_sequence_audio_fixtures", "--output", target)
            return [
                {"FixtureRoot": target / "animation_music", "Animation": True},
                {"FixtureRoot": target / "no_audio", "Silent": True},
                {"FixtureRoot": target, "Disabled": True},
            ]
        else:
            return [{}]
        return [{"FixtureRoot": target}]

    def execute(self, case):
        if case in ("tooling", "drivers"):
            suite = "verification" if case == "tooling" else "c8_build"
            self.command([sys.executable, "-B", "-m", "unittest", "discover", "-s", f"test/{suite}"])
        elif case == "core":
            self.command([*PS, HOST, "-Core"])
        elif case in ("size", "matrix"):
            import verify_size

            core = verify_size.core(self)
            rows = list(verify_size.pairs(self, case == "matrix"))
            return {
                "core": core,
                "profiles": len(rows),
                "pairs": sum(row["pairs"] for row in rows),
                "largest": max(rows, key=lambda row: row["flash"]),
                "results": rows,
            }
        elif case == "performance":
            import verify_render
            import verify_size

            verify_size.core(self, simulation=True)
            return verify_render.run(self.output / "simulation/project_58/firmware.elf", self.folder, WEB)
        else:
            for fixture in self.host_options(case):
                options = ["-OptionsJson", json.dumps(fixture, default=str)] if fixture else []
                self.command([*PS, HOST, "-Case", case, *options])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("-Changed", action="store_true", help="staged, unstaged and new firmware files")
    parser.add_argument("-Base", default="HEAD")
    parser.add_argument(
        "-Feature", action="append", default=[], help="host case from test/run_host_tests.ps1 -List"
    )
    for check in (*CHECKS, "release", "plan"):
        parser.add_argument("-" + check.title(), action="store_true", dest=check)
    args = parser.parse_args()
    requested = [name for name in CHECKS if getattr(args, name)]
    if args.release:
        requested.extend(CHECKS)
    if args.Changed:
        requested.extend(select(changed(args.Base)))
    if not requested and not args.Feature and not args.Changed:
        requested.append("core")
    for case in args.Feature:
        if not re.fullmatch("[a-z][a-z0-9-]*", case):
            parser.error("Invalid host case")
        requested.append(case)
    if "matrix" in requested:
        requested = [k for k in requested if k != "size"]
    plan = list(
        dict.fromkeys(case for name in requested for case in (CONTRACT if name == "contract" else [name]))
    )
    if any(name not in CHECKS for name in plan):
        inventory = json.loads(subprocess.check_output([*PS, HOST, "-Inventory"], cwd=ROOT))
        unknown = set(plan) - set(CHECKS) - inventory["cases"].keys()
        if unknown:
            parser.error(f"Unknown host cases: {sorted(unknown)}")
        if "core" in plan:
            plan = [case for case in plan if case not in inventory["core"]]
    features = (
        sorted({PROFILE_FEATURES[k] for k in requested if k in PROFILE_FEATURES}) if "size" in plan else []
    )
    print(json.dumps({"checks": plan, "extra_profiles_for": features}), flush=True)
    if args.plan or not plan:
        return 0
    ctx = Verification(features)
    report = ctx.folder / "report.json"
    print(report, flush=True)
    results = {}
    for case in plan:
        start = time.monotonic()
        ctx.log = ctx.folder / (case + ".log")
        try:
            data = ctx.execute(case)
            results[case] = {"status": "pass", "data": data}
        except Exception as exc:  # noqa: BLE001 - record traceback and continue independent checks
            with ctx.log.open("a", encoding="utf8") as log:
                traceback.print_exc(file=log)
            results[case] = {"status": "fail", "error": str(exc)[-350:]}
        item = results[case]
        item["seconds"] = round(time.monotonic() - start, 2)
        summary = item.get("error", "")
        if item.get("data"):
            summary = json.dumps({k: v for k, v in item["data"].items() if k != "results"})
        print(case, item["status"], item["seconds"], summary, flush=True)
        report.write_text(json.dumps({"checks": plan, "results": results}, indent=2) + "\n")
    return int(any(item["status"] != "pass" for item in results.values()))


if __name__ == "__main__":
    sys.exit(main())
