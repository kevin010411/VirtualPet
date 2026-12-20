"""Faults apply only to the ephemeral Renode peripheral. Never patch the ELF."""
import json
from pathlib import Path

import verify_render as render


def inject(source, fault):
    if fault == "stack":
        return source
    old, new = {
        "token": ("return 0xFE;", "return DelayedReadBlocks == 440 ? (byte)13 : (byte)254;"),
        "boot": ("return 0xFE;", "return DelayedReadBlocks == 1 ? (byte)13 : (byte)254;"),
        "flip": ("blockBytes--;", """blockBytes--;
                if (DelayedReadBlocks == 440 && blockBytes == 310)
                    return (byte)(card.Transmit(data) ^ 1);"""),
        "stuck": ("case 8: return (busy ?", "case 8: if (DelayedReadBlocks >= 440) return 2u; return (busy ?"),
    }[fault]
    if source.count(old) != 1:
        raise ValueError("Renode SPI probe changed")
    return source.replace(old, new)


def add_hooks(symbols, events):
    for name, label in [("petSpiFault", "reset"), ("Game::enterRuntimeFatal(", "fatal")]:
        pc = next(value for key, value in symbols.items() if key.startswith(name))
        events.append(f"""cpu AddHook {hex(pc)} "self.InfoLog('RECOVERY {label}')" """)


def check(fault, log, counter, frames, folder):
    if "RECOVERY fatal" in log:
        raise ValueError(f"Fatal during {fault}: {folder}")
    if fault == "stuck":
        if log.count("RECOVERY reset") != 1 or "Resetting platform" not in log:
            raise ValueError(f"No bounded SPI fault exit: {folder}")
    else:
        golden = json.loads(render.GOLDEN.read_text())["frames"]
        actual = [[f[k] for k in ("x", "y", "width", "height", "sha256", "screen_sha256")] for f in frames]
        if (counter("ready") != 1 or counter("blocks") <= 440 or counter("incomplete")
                or "RECOVERY reset" in log or "EVENT Confirm" not in log
                or len(actual) < 25 or actual[:25] != golden[:25]):
            raise ValueError(f"Recovery/visual mismatch during {fault}: {folder}")
    return {"fault": fault, "frames": len(frames)}


if __name__ == "__main__":
    import sys
    import tempfile
    folder = Path(tempfile.mkdtemp(dir=render.ROOT / ".pio/verify"))
    for case in sys.argv[1:] or ["boot", "token", "flip", "stuck", "stack"]:
        print(render.simulate(render.ROOT / ".pio/build/project_38/firmware.elf", folder,
                              render.ROOT.parent.parent / "web", sleep=False, fault=case), flush=True)
