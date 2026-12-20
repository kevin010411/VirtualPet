"""PlatformIO builds and limits for Web-generated C8 profiles."""

import csv
import hashlib
import json
import re
import subprocess
from pathlib import Path

from profile_size_report import (
    STM32_FLASH_BYTES,
    default_nm,
    default_platformio,
    parse_size_output,
    repo_root,
)

ROOT = repo_root()
RAM = 20 * 1024
# Leave a small maintenance margin on shipped feature pairs. A raw
# measurement without release references still reports the physical limit.
PAIR_HEADROOM = 256
BASE = ROOT / "docs/c8-pair-sizes.csv"
CORE = ROOT / "test/verification/core.ini.example"


def profiles(folder):
    with BASE.open(encoding="utf-8-sig") as stream:
        entries = list(csv.DictReader(stream))
        baseline = {(r["feature_a"], r["feature_b"]): r for r in entries}
        if not entries or len(entries) != len(baseline):
            raise ValueError("Empty or duplicate pair baseline")
    with (folder / "pairs.csv").open(encoding="utf8") as stream:
        rows = list(csv.DictReader(stream))
    actual = {(r["first"], r["second"]) for r in rows}
    if len(rows) != len(actual) or actual != baseline.keys():
        raise ValueError(f"Pair inventory changed or duplicated: {actual ^ baseline.keys()}")
    groups = {}
    for row in rows:
        name = row["profile"]
        if Path(name).name != name or not name.endswith(".ini"):
            raise ValueError(name)
        pair = row["first"], row["second"]
        if name != baseline[pair]["profile"]:
            raise ValueError(f"Resolver mapping changed for {pair}: {name}")
        groups.setdefault(name, []).append(baseline[pair])
    return sorted(groups.items(), key=lambda item: max(int(r["flash_bytes"]) for r in item[1]), reverse=True)


def budget(flash, static, reserved, references):
    if not 0 < flash < STM32_FLASH_BYTES:
        raise ValueError(f"Flash {flash} must be below {STM32_FLASH_BYTES}")
    if static <= 0 or reserved <= 0 or static + reserved > RAM:
        raise ValueError(f"RAM {static} + linker reservation {reserved} exceeds {RAM} or missing")
    for row in references:
        if "feature_a" in row and STM32_FLASH_BYTES - flash < PAIR_HEADROOM:
            raise ValueError(f"C8 pair has only {STM32_FLASH_BYTES - flash} bytes free, need {PAIR_HEADROOM}: {row}")
        if flash * 100 > int(row["flash_bytes"]) * 108:
            raise ValueError(f"Flash {flash} exceeds 8% growth vs {row}")
        if static > int(row["static_ram_bytes"]):
            raise ValueError(f"Static RAM {static} exceeds {row}")


def measure(elf, references):
    size = default_nm().replace("-nm", "-size")
    result = parse_size_output(elf.parent.name, subprocess.check_output([size, elf], text=True))
    sections = dict(
        re.findall(r"^(\.\S+)\s+(\d+)", subprocess.check_output([size, "-A", elf], text=True), re.MULTILINE)
    )
    reserved = int(sections["._user_heap_stack"])
    static = result.data + int(sections[".bss"]) + int(sections.get(".noinit", 0))
    if result.ram != static + reserved:
        raise ValueError(f"Unaccounted RAM sections: {sections}")
    image = elf.with_suffix(".bin").read_bytes()
    if len(image) != result.flash:
        raise ValueError("Binary length differs from ELF text + data")
    budget(result.flash, static, reserved, references)
    return {
        "flash": result.flash,
        "free": STM32_FLASH_BYTES - result.flash,
        "static_ram": static,
        "reserved": reserved,
        "sha256": hashlib.sha256(image).hexdigest(),
    }


def build(ctx, name, config, references):
    directory = ctx.output / name
    # Keep SCons dependency tracking per profile and share PlatformIO's object cache.
    ctx.command(
        [default_platformio(), "run", "-j", "8", "-c", config],
        PLATFORMIO_BUILD_DIR=str(directory),
        PLATFORMIO_BUILD_CACHE_DIR=str(ctx.output / "cache"),
    )
    elf = directory / "project_58/firmware.elf"
    return measure(elf, references)


def core(ctx, simulation=False):
    config = CORE
    if simulation:
        config = ctx.output / "simulation.ini"
        config.write_text(
            CORE.read_text()
            .replace("ENABLE_STARTUP_ANIMATION=0", "ENABLE_STARTUP_ANIMATION=1")
            .replace("APP_MAX_ACTION_EFFECTS=1\n", "APP_MAX_ACTION_EFFECTS=11\n")
        )
    reference = (
        {"flash_bytes": 50892, "static_ram_bytes": 8900}
        if simulation
        else {"flash_bytes": 50528, "static_ram_bytes": 8740}
    )
    return build(ctx, "simulation" if simulation else "core", config, [reference])


def sample(groups, features):
    remaining = set(features)
    for i, (name, rows) in enumerate(groups):
        covered = {row[key] for row in rows for key in ("feature_a", "feature_b")}
        if i == 0 or remaining & covered:
            yield name, rows
            remaining -= covered
    if remaining:
        raise ValueError(f"Missing C8 profiles: {remaining}")


def pairs(ctx, full):
    folder = ctx.folder / "profiles"
    ctx.web_command("scripts.generate_c8_pair_profiles", folder)
    groups = profiles(folder)
    selected = groups if full else list(sample(groups, ctx.features))
    for i, (name, rows) in enumerate(selected):
        target = "pair-" + Path(name).stem
        print(f"{i + 1}/{len(selected)} {name}", flush=True)
        result = build(ctx, target, folder / name, rows)
        record = dict(profile=name, pairs=len(rows), **result)
        with (ctx.folder / "sizes.jsonl").open("a") as progress:
            print(json.dumps(record), file=progress)
        yield record
