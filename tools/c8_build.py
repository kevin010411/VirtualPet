"""Select optional library drivers before PlatformIO builds the C8 framework."""
from pathlib import Path
import runpy

Import("env")

# Web exports select the compact implementations. Only remove the switches
# owned by the requested driver, never a game's features or storage limits.
COMPACT_FLAGS = {
    "buttons": ("-DHAL_EXTI_MODULE_DISABLED",),
    "timer": ("-DHAL_TIM_MODULE_DISABLED",),
    "serial": (
        "-DPIO_FRAMEWORK_ARDUINO_SERIAL_DISABLED",
        "-DENABLE_ARDUINO_SERIAL=0",
        "-DNO_GLOBAL_SERIAL",
    ),
    "adc": (),
}


def hardware_flags(build, requested):
    flags = []
    if build.GetProjectOption("custom_c8_panel", "st7735") != "st7735":
        raise ValueError("C8 uses a fixed 128x160 ST7735. Remove custom_c8_panel.")

    timer = build.GetProjectOption("custom_c8_sample_timer", "tim4")
    if timer == "tim3":
        flags.append("-DC8_SAMPLE_TIM3")
    elif timer != "tim4":
        raise ValueError("Expected tim3 or tim4")

    pins = build.GetProjectOption("custom_c8_buttons", "").replace(",", " ").split()
    pins = pins or ["PA10", "PA11", "PA12"]
    # Exclude the board's SPI, ADC, PWM, indicator, SWD/JTAG and oscillator pins.
    available = set("PA1 PA10 PA11 PA12 PB1 PB5 PB6 PB7 PB8 PB9 PB10 PB11".split())
    if len(pins) != 3 or not set(pins) <= available:
        raise ValueError("Expected three available button pins: " + " ".join(sorted(available)))
    if len({pin[2:] for pin in pins}) != 3:
        raise ValueError("Each wake button needs a different EXTI line")
    for role, pin in zip(("PREVIOUS", "CONFIRM", "NEXT"), pins):
        flags.append(f"-DC8_BUTTON_{role}={pin}")
        if "buttons" not in requested:
            flags.append(f"-DC8_{role}_LINE={pin[2:]}")
    if "buttons" not in requested:
        for port in ("A", "B"):
            mask = sum(1 << int(pin[2:]) for pin in pins if pin[1] == port)
            flags.append(f"-DC8_WAKE_{port}={mask}")
    return flags


def fixed_pinmap(build, node):
    # The compact board uses SPI1 on PA5/6/7 and SPI2 on PB13/14/15.
    # Its GPIO, ADC and timer drivers do not remap any peripherals.
    path = Path(node.srcnode().get_abspath())
    source = path.read_text(encoding="utf8")
    call = "pin_SetAFPin(gpio, pin, afnum);"
    if source.count(call) != 2:
        raise ValueError("Review STM32F1 pinmap before specializing fixed C8 wiring")
    source = source.replace(call, """if (afnum == AFIO_SPI1_DISABLE)
          pin_SetAFPin(gpio, pin, AFIO_SPI1_DISABLE);
        else
          pin_SetAFPin(gpio, pin, AFIO_NONE);""")
    target = Path(build.subst("$BUILD_DIR")) / "protected" / path.name
    target.parent.mkdir(parents=True, exist_ok=True)
    if not target.exists() or target.read_text(encoding="utf8") != source:
        target.write_text(source, encoding="utf8")
    return build.File(str(target))


def configure(build):
    requested = set(build.GetProjectOption("custom_c8_drivers", "").replace(",", " ").split())
    unknown = requested.difference(COMPACT_FLAGS)
    if unknown:
        raise ValueError("Unknown C8 driver(s): " + ", ".join(sorted(unknown)))

    extra = hardware_flags(build, requested)
    if requested or extra:
        flags = build["BUILD_FLAGS"]
        remove = {flag for driver in requested for flag in COMPACT_FLAGS[driver]}
        missing = remove.difference(flags)
        if missing:
            raise ValueError("Expected Web C8 build flags: " + ", ".join(sorted(missing)))
        selected = ["-Oz" if flag == "-Os" else flag for flag in flags if flag not in remove]
        if "adc" in requested:
            selected.append("-DC8_ARDUINO_ADC")
        build.Replace(BUILD_FLAGS=selected + extra)

    if not requested and "-DC8_FIXED_PANEL" in build["BUILD_FLAGS"]:
        build.AddBuildMiddleware(fixed_pinmap, "*pinmap.c")

    # This unrelated controller unconditionally references Serial.
    build.AddBuildMiddleware(lambda node: None, "*Adafruit_ST7796S.cpp")


configure(env)
# Keep the F103C8 image in one LTO partition to share cold paths across modules.
if hasattr(env, "Append"):
    env.Append(LINKFLAGS=["-Oz", "-flto-partition=one", "-fno-inline-functions-called-once"])
runpy.run_path(str(Path(env.subst("$PROJECT_DIR")) / "tools/sd_build.py"), init_globals={"env": env})
