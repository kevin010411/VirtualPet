"""Remeasure representative Web profiles. Keep release baselines independent."""
import json
import sys
import subprocess

from verify import Verification, WEB
from verify_size import build, default_platformio, default_nm, parse_size_output


def main():
    sys.path.insert(0, str(WEB))
    from scripts.generate_c8_pair_profiles import build_state, resolve_profile
    ctx = Verification([])
    ctx.log = ctx.folder / "build.log"
    print(ctx.folder, flush=True)
    for features in [("gd32",), (), ("capture_game",), ("story_editor",), ("shop", "collection_catalog"),
                     ("sequence_audio", "instruction_response")]:
        name = "+".join(features) or "base"
        if sys.argv[1:] and name not in sys.argv[1:]:
            continue
        config = ctx.folder / (name + ".ini")
        gd = name == "gd32"
        options = {"mcu": "gd32f103cbt6-108mhz"} if gd else {}
        config.write_text(resolve_profile(58, build_state(() if gd else features), **options))
        if gd:
            directory = ctx.output / "gd32"
            ctx.command([default_platformio(), "run", "-j", "8", "-c", config],
                        PLATFORMIO_BUILD_DIR=str(directory))
            elf = directory / "project_58/firmware.elf"
            result = parse_size_output(name, subprocess.check_output(
                [default_nm().replace("-nm", "-size"), elf], text=True))
            if elf.with_suffix(".bin").stat().st_size != result.flash:
                raise ValueError("GD32 binary and ELF sizes differ")
            data = {"flash": result.flash, "ram_with_reservation": result.ram}
            if result.flash >= 131072 or result.ram > 20480:
                raise ValueError(data)
        else:
            data = build(ctx, "sample-" + name, config, [])
        print(name, data, flush=True)
        with (ctx.folder / "sizes.jsonl").open("a") as out:
            print(json.dumps(dict(profile=name, **data)), file=out)


if __name__ == "__main__":
    main()
