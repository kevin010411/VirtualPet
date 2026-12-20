"""SPI and SD safeguards shared by the two F103 boards."""
from pathlib import Path

if "env" not in globals():
    Import("env")

def replace_once(source, before, after):
    if source.count(before) != 1:
        raise ValueError("Unsupported F103 driver source, review " + before)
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
        source = '#include <stm32f1xx_ll_spi.h>\nextern "C" void petSpiFault(void);\n' + source
        # Bound only a completely silent CMD0. Once the card responds,
        # keep SdFat's full initialization budget for slow media.
        source = replace_once(source, "  timeout.set(SD_INIT_TIMEOUT);", """  timeout.set(SD_INIT_TIMEOUT);
  Timeout silence(250);
  bool answered = false;""")
        source = replace_once(source, """    if (timeout.timedOut()) {
      sdError(SD_CARD_ERROR_CMD0);""", """    answered |= m_status != 0xff;
    if ((!answered && silence.timedOut()) || timeout.timedOut()) {
      sdError(SD_CARD_ERROR_CMD0);""")
        # Once two ticks have elapsed, yield between token polls. SD I/O
        # runs in the foreground, SysTick continues to sample keys and time.
        source = replace_once(source, """  Timeout timeout(SD_READ_TIMEOUT);
  while ((m_status = spiReceive()) == 0XFF) {
    if (timeout.timedOut()) {""", """  const uint32_t waiting = millis();
  while ((m_status = spiReceive()) == 0XFF) {
    const uint32_t elapsed = millis() - waiting;
    if (elapsed >= 2) __WFI();
    if (elapsed > SD_READ_TIMEOUT) {""")
        # SPI1 is dedicated to the card on both boards. Start the next byte
        # before folding the previous one into the CRC. Keep register reads generic.
        source = replace_once(source, "  // transfer data\n  // cppcheck wrong - Due can return non-zero.",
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


env.AddBuildMiddleware(protected_driver, "*spi_com.c")
env.AddBuildMiddleware(protected_driver, "*SdSpiCard.cpp")
