"""Faults apply only to the ephemeral Renode peripheral. Never patch the ELF."""
import json
from pathlib import Path

import verify_render as render


def inject(source, fault):
    if fault in ("remove", "absent", "mount_tap"):
        # Present until the middle of playback. Further data transfers
        # receive no token. A user retry must remount on a clean boot.
        old = "SelectedBytes++;"
        if source.count(old) != 1:
            raise ValueError("Unexpected SPI model")
        # MCU reset does not insert a card. Keep it absent until the
        # monitor explicitly reconnects the same persistent image.
        marker = "public CardSlot CardSlot { get; }"
        if source.count(marker) != 1:
            raise ValueError("SPI slot hook missing")
        source = source.replace(marker, marker + """
        public void Reinsert()
        {
            CardSlot.Reinsert();
        }""")
        source = source.replace("private readonly SDCard card;", """private readonly SDCard card;
        private bool reinserted, absent;
        public void Reinsert()
        {
            if(!absent) throw new System.InvalidOperationException("Card was not removed");
            card.FinishTransmission();
            Reset();
            reinserted = true;
            absent = false;
        }""")
        threshold = 0 if fault == "mount_tap" else 440
        return source.replace(old, old + f"""
            if(!reinserted && DelayedReadBlocks >= {threshold}) absent = true;
            if(absent) return 0xFF;""")
    if fault in ("stack", "slow", "dma"):
        return source
    old, new = {
        "burst": ("return 0xFE;", "return DelayedReadBlocks >= 440 && DelayedReadBlocks <= 444 ? (byte)13 : (byte)254;"),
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
    if fault == "mount_tap":
        before, _, after = log.partition("PHASE1_RESULT retryDeadline")
        reset = "Resetting platform with SYSRESETREQ"
        if (counter("polling") <= 0 or counter("ready") != 1 or counter("blocks") <= 0
                or before.count(reset) != 1 or reset in after or "RECOVERY " in log
                or "EVENT Confirm " in log or "EVENT end " not in after or counter("incomplete")):
            raise ValueError(f"Tap during missing-card initialization failed: {folder}")
        return dict(fault=fault, fresh_blocks=counter("blocks"), retry=True)
    if fault in ("burst", "remove", "absent"):
        if "RECOVERY fatal" not in log or counter("ready") or "RECOVERY reset" in log:
            raise ValueError(f"Repeated failure did not reach safe screen: {folder}")
        result = {"fault": fault, "safe": True}
        if fault == "burst":
            return result
        resets = "Resetting platform with SYSRESETREQ"
        if fault == "absent" and (counter("missing") or log.split("PHASE1_RESULT missing")[0].count(resets) != 1):
            raise ValueError(f"Missing card did not stay in recovery: {folder}")
        after = log.split("PHASE1_RESULT remounted")[-1]
        if (log.count(resets) != (2 if fault == "absent" else 1) or counter("remounted") != 1
                or counter("freshBlocks") <= 0 or counter("playing") != 1
                or after.count("EVENT Previous ") != 1 or "EVENT end " not in after.split("EVENT Previous ")[-1]):
            raise ValueError(f"Unable to remount after retry: {folder}")
        return dict(result, fresh_blocks=counter("freshBlocks"), playable=True)
    if "RECOVERY fatal" in log:
        raise ValueError(f"Fatal during {fault}: {folder}")
    if fault in ("slow", "dma"):
        if not counter("ready") or "RECOVERY reset" in log or any(
                log.count("cpu: EVENT " + key + " ") != 1 for key, _ in render.BUTTONS):
            raise ValueError(f"Lost input after {fault}: {folder}")
        if fault == "dma" and "DMA_INJECTED" not in log:
            raise ValueError("DMA failure not injected")
        # The panel counts every aborted CS window, including the injected
        # transfer. Require exactly that one abort and every recovered pixel.
        if fault == "dma":
            golden = json.loads(render.GOLDEN.read_text())["frames"]
            actual = [[f[k] for k in ("x", "y", "width", "height", "sha256", "screen_sha256")] for f in frames]
            if actual != golden:
                raise ValueError(f"Wrong pixels after DMA replay: {folder}")
        if not frames or counter("incomplete") != int(fault == "dma"):
            raise ValueError(f"Incomplete final draw: {folder}")
        result = {"fault": fault, "frames": len(frames), "buttons": 3}
        if fault == "slow":
            import re
            times = re.findall(r"cpu: EVENT (Previous|Next|Confirm) (\d+)", log)
            if [key for key, _ in times] != [key for key, _ in render.BUTTONS]:
                raise ValueError("Unexpected key order")
            delays = {key: (int(ns) - 8_000_000_000 - i * 1_245_000_000) / 1e6
                      for i, (key, ns) in enumerate(times)}
            result["callback_ms"] = delays
            if min(delays.values()) < 0 or max(delays.values()) > 300:
                raise ValueError(f"Slow key dispatch {delays}: {folder}")
        return result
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
    root = render.ROOT / ".pio/verify"
    root.mkdir(parents=True, exist_ok=True)
    folder = Path(tempfile.mkdtemp(dir=root))
    for case in sys.argv[1:] or ["stack", "burst", "dma", "slow", "boot", "token", "flip", "stuck"]:
        print(render.simulate(render.ROOT / ".pio/build/project_38/firmware.elf", folder,
                              render.ROOT.parent.parent / "web", sleep=False, fault=case), flush=True)
