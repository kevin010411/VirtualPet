"""Select optional library drivers before PlatformIO builds the C8 framework."""
from pathlib import Path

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


def replace_once(source, before, after):
    if source.count(before) != 1:
        raise ValueError("Unsupported C8 driver source, review " + before)
    return source.replace(before, after)


def protected_driver(build, node):
    # Generate private translation units. Do not edit the installed framework
    # or shared PlatformIO library cache. Fail closed on upstream changes.
    path = Path(node.srcnode().get_abspath())
    source = path.read_text(encoding="utf8")
    if path.name == "spi_com.c":
        for flag, invert in (("TXE", "!"), ("RXNE", "!"), ("BSY", "")):
            wait = f"while ({invert}LL_SPI_IsActiveFlag_{flag}(_SPI))"
            source = replace_once(source, wait + ";", wait + " { if (HAL_GetTick() - tickstart >= 10) petSpiFault(); }")
        # Check the time only when the shifter is blocked. The transfer
        # length is finite and normal sector traffic does not need 512 ticks.
        source = replace_once(source, """      if ((SPI_TRANSFER_TIMEOUT != HAL_MAX_DELAY) &&
          (HAL_GetTick() - tickstart >= SPI_TRANSFER_TIMEOUT)) {
        ret = SPI_TIMEOUT;
        break;
      }""", "")
        # An expired flag wait escapes before the framework can swallow the error.
        source = 'extern void petSpiFault(void);\n' + source
    else:
        header = (path.parent / "SdSpiCard.h").as_posix()
        source = replace_once(source, '#include "SdSpiCard.h"', f'#include "{header}"')
        # SPI cards transmit the sector CRC even with command CRC checking off.
        # Retain upstream handling for register reads and for USE_SD_CRC builds.
        source = replace_once(source, "  // discard crc\n  spiReceive();\n  spiReceive();",
                              Path(build.subst("$PROJECT_DIR/tools/sd_sector_crc.inc")).read_text())
        source = replace_once(source, """    if (!readData(dst)) {
      goto fail;
    }""", """    if (!readData(dst)) {
      if (!readStop() || !readStart(sector + i) || !readData(dst)) {
        if (m_state == READ_STATE) readStop();
        goto fail;
      }
      m_errorCode = savedError;
    }""")
        source = replace_once(source, "  if (sdState() != READ_STATE || sector != m_curSector) {",
                              "  const uint8_t savedError = m_errorCode;\n  if (sdState() != READ_STATE || sector != m_curSector) {")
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
        selected = [flag for flag in flags if flag not in remove]
        if "adc" in requested:
            selected.append("-DC8_ARDUINO_ADC")
        build.Replace(BUILD_FLAGS=selected + extra)

    # This unrelated controller unconditionally references Serial.
    build.AddBuildMiddleware(lambda node: None, "*Adafruit_ST7796S.cpp")


configure(env)
env.AddBuildMiddleware(protected_driver, "*spi_com.c")
env.AddBuildMiddleware(protected_driver, "*SdSpiCard.cpp")
