"""Renode project-38 regression probe. Uses the sibling simulator's board and decoder."""

import hashlib
import json
import math
import os
import re
import statistics
import subprocess
import sys
import tempfile
from pathlib import Path

from profile_size_report import default_nm, repo_root

ROOT = repo_root()
SCRIPTS = Path(os.environ.get("RENODE_SCRIPTS", ROOT.parent.parent / "renode/scripts")).resolve()
GOLDEN = ROOT / "test/verification/render.json"
BUTTONS = [("Previous", 10), ("Next", 12), ("Confirm", 11)]


def hooks(elf):
    nm = default_nm()
    table = subprocess.check_output([nm, "-Cn", elf], text=True)
    symbols = {name: int(pc, 16) for pc, name in re.findall(r"^([\da-f]+) \w (.+)$", table, re.MULTILINE)}
    draw = next(pc for name, pc in symbols.items() if name.startswith("Renderer::ShowAnimationFrame("))
    end = min(pc for pc in symbols.values() if pc > draw)
    asm = subprocess.check_output(
        [
            nm.replace("-nm", "-objdump"),
            "-d",
            "--start-address=" + hex(draw),
            "--stop-address=" + hex(end),
            elf,
        ],
        text=True,
    )
    returns = re.findall(
        r"^\s*([\da-f]+):[^\n]*(?:(?:pop|ldmia)(?:\.w)?\s+(?:sp!,\s*)?\{[^}]*pc\}|bx\s+lr)\s*$",
        asm,
        re.MULTILINE,
    )
    if not returns:
        raise ValueError("No frame return hook. Check the compiler disassembly.")
    events = [(draw, "start"), (symbols["HardFault_Handler"], "fault")]
    events.extend((int(pc, 16), "end") for pc in returns)
    events.extend((symbols[f"on{name}Button()"], name) for name, _ in BUTTONS)
    return symbols, [
        f"""cpu AddHook {hex(pc)} "self.InfoLog('EVENT {event} %d %d' % (machine.ElapsedVirtualTime.TimeElapsed.TotalNanoseconds,self.ExecutedInstructions))" """
        for pc, event in events
    ]


def metrics(log):
    events = re.findall(r"cpu: EVENT (\w+) (\d+) (\d+)", log)
    durations, instructions = [], []
    start = None
    result = {}
    for name, time, count in events:
        time, count = int(time), int(count)
        if name == "start" and start is None:
            start = time, count
        elif name == "end" and start:
            durations.append(time - start[0])
            instructions.append(count - start[1])
            start = None
        elif name in dict(BUTTONS) and name not in result:
            result[name] = time
        else:
            raise ValueError(f"Unexpected event {name}")
    if start or len(durations) < 10:
        raise ValueError("Incomplete draw trace")
    for i, (button, _) in enumerate(BUTTONS):
        edge = 2_400_000_000 + i * 370_000_000
        latency = result.pop(button) - edge
        if not 0 <= latency < 370_000_000:
            raise ValueError(f"Invalid {button} interrupt timing")
        result[button + "_handler_ns"] = latency
        result[button + "_next_draw_ns"] = next(
            int(t) - edge for key, t, _ in events if key == "end" and int(t) > edge + latency
        )
    result.update(
        draw_median_ns=statistics.median(durations),
        draw_p95_ns=sorted(durations)[math.ceil(len(durations) * 0.95) - 1],
        draw_instructions=sum(instructions),
    )
    return result


def compare(actual, baseline):
    if actual["frames"] != baseline["frames"] or actual["bundle"] != baseline["bundle"]:
        raise ValueError("SD package or RGB565 capture sequence changed")
    if actual["draws"] != baseline["draws"]:
        raise ValueError("Draw count changed")
    limits = baseline["metrics"]
    if limits.keys() != actual["metrics"].keys():
        raise ValueError("Performance counters changed")
    slower = {k: (v, actual["metrics"][k]) for k, v in limits.items() if actual["metrics"][k] > v}
    if slower:
        raise ValueError(f"Regression (baseline, measured): {slower}")


def monitor_output(log):
    # Renode may asynchronously print a pause notification between a label and its value.
    return re.sub(r"^\[[\d:.]+\] \[INFO\] test: Machine paused\.\s*$", "", log, flags=re.MULTILINE)


def simulate(elf, output, web, *, sleep, fault=None, bundle=None):
    sys.path.insert(0, str(SCRIPTS))
    import render

    renode = Path(os.environ.get("RENODE_EXE", ROOT / ".pio/renode-1.17.1/renode.exe"))
    bundle = bundle or SCRIPTS.parent / "examples/project-38/sd-card.zip"
    folder = Path(tempfile.mkdtemp(dir=output))
    print(folder, flush=True)
    card = folder / "sd.img"
    capacity, entries = render.make_bundle_card(bundle, card)
    _, matches, _ = render.expected_frames(web, dict(render.flatten_files(entries)))
    board = render.platform_for_render(renode, folder, card, capacity, 100, 64000000, 10000 if fault == "slow" else 830)
    # Count delayed SD responses in a temporary simulator copy only.
    source = (SCRIPTS / "Phase1Peripherals.cs").read_text(encoding="utf8")
    probe = folder / "SdProbe.cs"
    for old, new in [
        ("public int SelectedBytes {", "public int Polls; public int SelectedBytes {"),
        ("if(readDelay.Enabled) return 0xFF;", "if(readDelay.Enabled) { Polls++; return 0xFF; }"),
        ("public int SelectedBytes =>", "public int Polls => CardSlot.Polls; public int SelectedBytes =>"),
    ]:
        if source.count(old) != 1:
            raise ValueError("SD probe incompatible with simulator")
        source = source.replace(old, new)
    if fault:
        from recovery_probe import inject
        source = inject(source, fault)
    probe.write_text(source, encoding="utf8")
    # Capture small DMA windows (including button icons) as well as animation frames.
    panel = folder / "TimedDmaProbe.cs"
    panel_source, count = re.subn(
        r"WindowWidth == Width &&\s+WindowHeight >= 96 && ",
        "",
        (SCRIPTS / panel.name).read_text(encoding="utf8"),
    )
    if count != 1:
        raise ValueError("TFT probe incompatible with simulator")
    # Recent C8 firmware leaves SPI2 in byte mode. The sibling probe's original
    # Pump only handles GD32-style halfword transfers and silently stalls C8 DMA.
    if "const uint supportedMode =" in panel_source:
        for old, new in [
            ("(1u << 7) | (1u << 8) | (1u << 10);", "(1u << 7);"),
            ("while(remaining != 0 && spi.CanRequest)", """var widths = (ccr >> 8) & 15;
            if(widths != 0 && widths != 5) return;
            while(remaining != 0 && spi.CanRequest)"""),
            ("spi.QueueWord(bus.ReadWord(memoryAddress),", "spi.QueueWord(widths == 0 ? bus.ReadByte(memoryAddress) : bus.ReadWord(memoryAddress),"),
            ("memoryAddress += 2;", "memoryAddress += widths == 0 ? 1u : 2u;"),
        ]:
            if panel_source.count(old) != 1:
                raise ValueError("DMA width probe incompatible with simulator")
            panel_source = panel_source.replace(old, new)
    if fault == "dma":
        old = "if((ccr & 2) != 0) IRQ.Set();"
        if panel_source.count(old) != 1:
            raise ValueError("DMA injection point missing")
        panel_source = panel_source.replace(old, """
            if(CompletedBatches == 100) {
                this.Log(Antmicro.Renode.Logging.LogLevel.Warning, "DMA_INJECTED");
                isr = 9u << 16;
            }
            if((ccr & 2) != 0) IRQ.Set();""")
    panel.write_text(panel_source, encoding="utf8")
    path = render.monitor_path
    symbols, events = hooks(elf)
    if fault:
        from recovery_probe import add_hooks
        add_hooks(symbols, events)
    commands = [
        'mach create "test"',
        f"include {path(probe)}",
        f"include {path(panel)}",
        f"machine LoadPlatformDescription {path(board)}",
        f"sysbus LoadELF {path(elf)}",
        "emulation SetAdvanceImmediately true",
        "cpu PerformanceInMips 72",
        *events,
    ]
    if fault == "stack":
        # Sparse high-water sample, not a proof of maximum stack usage.
        floor = symbols["_end"] + symbols["_Min_Heap_Size"]
        top = symbols["_estack"]
        markers = list(range(top - 128, floor, -128))
        for address in markers:
            commands.append(f"sysbus WriteDoubleWord {hex(address)} 0x51acbeef")
    commands.extend(f"sysbus.gpioPortA OnGPIO {pin} true" for _, pin in BUTTONS)
    if sleep:
        # Renode lacks the board RTC. Stub only in this second VM, leaving the ELF intact.
        # Thumb: movs r2,#0; str r2,[r0]; str r2,[r1]; movs r0,#1; bx lr.
        rtc = symbols["RtcClock::pollSeconds(unsigned long&, unsigned long&)"]
        for offset, word in enumerate((0x2200, 0x6002, 0x600A, 0x2001, 0x4770)):
            commands.append(f"sysbus WriteWord {hex(rtc + 2 * offset)} {hex(word)}")
    if fault == "mount_tap":
        # Start without a card. Tap during the first CMD0 poll and release
        # well before the fallback. Insert only after the single reset.
        commands.extend(['emulation RunFor "0.70"', 'echo "PHASE1_RESULT polling"',
                         'sysbus.spi1 SelectedBytes', 'sysbus.gpioPortA OnGPIO 11 false',
                         'emulation RunFor "0.045"', 'sysbus.gpioPortA OnGPIO 11 true',
                         'emulation RunFor "0.70"', 'echo "PHASE1_RESULT retryDeadline"',
                         'sysbus.spi1 Reinsert', 'emulation RunFor "1.8"'])
    else:
        commands.append('emulation RunFor "8.0"' if fault == "slow" else 'emulation RunFor "2.4"')
    if sleep:
        # Advance the idle deadline in simulated RAM. PowerController has one uint32_t field.
        wake = next(pc for name, pc in symbols.items() if name.endswith("::wakeCount"))
        commands.extend(
            [
                'echo "SLEEP_TEST"',
                f"sysbus WriteDoubleWord {hex(symbols['powerController'])} 0xfffe0000",
                'emulation RunFor "5.55"',
                'echo "PHASE1_RESULT asleep"',
                f"sysbus ReadByte {hex(symbols['g_isSleeping'])}",
                'echo "PHASE1_RESULT wakeBefore"',
                f"sysbus ReadDoubleWord {hex(wake)}",
                'echo "PHASE1_RESULT idleStart"',
                "cpu ExecutedInstructions",
                'emulation RunFor "0.25"',
                'echo "PHASE1_RESULT idleEnd"',
                "cpu ExecutedInstructions",
                "sysbus.gpioPortA OnGPIO 10 false",
                'emulation RunFor "0.12"',
                "sysbus.gpioPortA OnGPIO 10 true",
                'emulation RunFor "0.55"',
                'echo "PHASE1_RESULT sleepingAfter"',
                f"sysbus ReadByte {hex(symbols['g_isSleeping'])}",
                'echo "PHASE1_RESULT wakeAfter"',
                f"sysbus ReadDoubleWord {hex(wake)}",
                'echo "PHASE1_RESULT afterWake"',
                "cpu ExecutedInstructions",
                'echo "PHASE1_RESULT dmaErrors"',
                "sysbus.spi2 IncompleteDmaWindows",
            ]
        )
    else:
        keys = BUTTONS[:2] if fault in ("remove", "absent", "burst") else BUTTONS
        for _, pin in ([] if fault == "mount_tap" else keys):
            commands.extend(
                [
                    f"sysbus.gpioPortA OnGPIO {pin} false",
                    'emulation RunFor "0.045"' if fault == "slow" else 'emulation RunFor "0.12"',
                    f"sysbus.gpioPortA OnGPIO {pin} true",
                    'emulation RunFor "1.2"' if fault == "slow" else 'emulation RunFor "0.25"',
                ]
            )
        if fault in ("remove", "absent", "burst"):
            commands.append('emulation RunFor "1.2"')
        counters = {
            "instructions": "cpu ExecutedInstructions",
            "polls": "sysbus.spi1 Polls",
            "blocks": "sysbus.spi1 DelayedReadBlocks",
            "incomplete": "sysbus.spi2 IncompleteDmaWindows",
        }
        for field, command in counters.items():
            commands.extend([f'echo "PHASE1_RESULT {field}"', command])
    if fault:
        commands.extend(['echo "PHASE1_RESULT ready"', f"sysbus ReadByte {hex(symbols['g_gameReady'])}"])
    if fault in ("remove", "absent"):
        def retry():
            commands.extend(['sysbus.gpioPortA OnGPIO 11 false', 'emulation RunFor "0.08"'])
            commands.extend(f"sysbus.gpioPortA OnGPIO {pin} true" for _, pin in BUTTONS)

        if fault == "absent":
            retry()
            # Silent card: both attempts and panel startup must leave
            # recovery ready for another press within this window.
            commands.extend(['emulation RunFor "1.6"', 'echo "PHASE1_RESULT missing"',
                             f"sysbus ReadByte {hex(symbols['g_gameReady'])}"])
        commands.append("sysbus.spi1 Reinsert")
        retry()
        commands.extend(['emulation RunFor "2.4"', 'echo "PHASE1_RESULT remounted"',
                         f"sysbus ReadByte {hex(symbols['g_gameReady'])}",
                         'echo "PHASE1_RESULT freshBlocks"', 'sysbus.spi1 DelayedReadBlocks',
                         'sysbus.gpioPortA OnGPIO 10 false', 'emulation RunFor "0.12"',
                         'sysbus.gpioPortA OnGPIO 10 true', 'emulation RunFor "0.25"',
                         'echo "PHASE1_RESULT playing"', f"sysbus ReadByte {hex(symbols['g_gameReady'])}"])
    if fault == "stack":
        heap = next(pc for name, pc in symbols.items() if name.startswith("heap_end"))
        commands.extend(['echo "PHASE1_RESULT heap"', f"sysbus ReadDoubleWord {hex(heap)}"])
        for i, address in enumerate(markers):
            commands.extend([f'echo "PHASE1_RESULT mark{i}"', f"sysbus ReadDoubleWord {hex(address)}"])
    script = folder / "run.resc"
    script.write_text("\n".join(commands + ['echo "DONE"', ""]), encoding="utf8")
    config = folder / "config"
    config.write_text(
        f"[general]\nhistory-path = {folder / 'history'}\ncollapse-repeated-log-entries = False\n"
    )
    logfile = folder / "renode.log"
    with logfile.open("w") as stream:
        subprocess.run(
            [renode, "--disable-gui", "--console", "--plain", "--config", config],
            input=f"include {path(script)}\nquit\n",
            text=True,
            stdout=stream,
            stderr=subprocess.STDOUT,
            timeout=600,
            check=True,
        )
    log = monitor_output(logfile.read_text(errors="replace"))

    def counter(field):
        (value,) = render.report_values(log, field)
        return value

    if "DONE" not in log or "EVENT fault" in log:
        raise ValueError(f"Simulator failure: {folder}")
    if sleep:
        if (
            counter("dmaErrors")
            or counter("asleep") != 1
            or counter("sleepingAfter")
            or counter("wakeBefore")
            or counter("wakeAfter") != 1
        ):
            raise ValueError(f"Sleep or wake failure: {folder}")
        awake = log.split("PHASE1_RESULT idleEnd")[-1]
        if re.search(r"EVENT (Previous|Next|Confirm)", log) or not re.search(
            r"EVENT start .*EVENT end ", awake, re.DOTALL
        ):
            raise ValueError("Wake key dispatched as input or missing redraw")
        report = {}
        report["wake_instructions"] = counter("afterWake") - counter("idleEnd")
        report["sleep_instructions"] = counter("idleEnd") - counter("idleStart")
        return report

    if fault == "stack":
        # Renderer allocates its DMA buffers on the heap. Do not classify
        # their writes as stack growth.
        floor = max(floor, counter("heap"))
        changed = [top - address for i, address in enumerate(markers)
                   if address >= floor and counter(f"mark{i}") != 0x51acbeef]
        if not changed or max(changed) + 1024 >= top - floor or counter("ready") != 1:
            raise ValueError(f"Stack guard or startup failure: {folder}")
        return {"sampled_depth": max(changed), "available": top - floor}
    if fault:
        from recovery_probe import check
        return check(fault, log, counter, render.capture_report(folder, matches), folder)
    report = metrics(log)
    report.update({key: counter(key) for key in counters})
    captures = render.capture_report(folder, matches)
    if (
        report.pop("incomplete")
        or any(v <= 0 for v in report.values())
        or not captures
        or len(captures) >= 100
        or not all(f["matches"] for f in captures if f["width"] == 128 and f["height"] >= 96)
    ):
        raise ValueError(f"Incomplete simulation or Web asset mismatch: {folder}")
    actual = {
        "bundle": hashlib.sha256(bundle.read_bytes()).hexdigest(),
        "metrics": report,
        "draws": log.count("cpu: EVENT end "),
        "frames": [[f[k] for k in ("x", "y", "width", "height", "sha256", "screen_sha256")] for f in captures],
    }
    return actual


def run(elf, output, web):
    actual = simulate(elf, output, web, sleep=False)
    (output / "interaction.json").write_text(json.dumps(actual, indent=2) + "\n")
    actual["metrics"].update(simulate(elf, output, web, sleep=True))
    (output / "render.json").write_text(json.dumps(actual, indent=2) + "\n")
    compare(actual, json.loads(GOLDEN.read_text()))
    return dict(frames=len(actual["frames"]), **actual["metrics"])
