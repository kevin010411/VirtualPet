#include "platform/FixedPanel.h"
#include <cassert>
#include <stm32f1xx_ll_spi.h>

int main()
{
    SPIClass spi;
    fake.bus = &spi;
    FixedPanel panel(&spi, 0, 1, -1);
    constexpr int column = 0x1002a, row = 0x1002b, pixels = 0x1002c;
    auto expect = [&](std::vector<int> words) {
        assert(spi.depth == 0 && pins[0] == HIGH);
        assert(spi.words == words);
        spi.words.clear();
    };
    const uint16_t image[] = {1, 2, 3, 4, 5, 6, 7, 8, 9};
    panel.drawRGBBitmap(-1, -1, image, 3, 3);
    expect({column, 0, 1, row, 0, 1, pixels, 5, 6, 8, 9});
    panel.drawRGBBitmap(127, 159, image, 3, 3);
    expect({column, 127, 127, row, 159, 159, pixels, 1});
    panel.drawRGBBitmap(-3, 0, image, 3, 3);
    expect({});
    panel.fillRect(126, 159, 8, 6, 0x1234);
    expect({column, 126, 127, row, 159, 159, pixels, 0x1234, 0x1234});
    panel.setTextSize(2);
    panel.setCursor(117, 0);
    panel.setTextColor(0xabcd);
    panel.write(1);
    expect({column, 0, 1, row, 16, 17, pixels, 0xabcd, 0xabcd, 0xabcd, 0xabcd,
            column, 8, 9, row, 30, 31, pixels, 0xabcd, 0xabcd, 0xabcd, 0xabcd});
    panel.drawLine(2, 0, 1, 2, 7);
    expect({column, 2, 2, row, 0, 0, pixels, 7,
            column, 2, 2, row, 1, 1, pixels, 7,
            column, 1, 1, row, 2, 2, pixels, 7});
    panel.enableSleep(false);
    expect({0x10011});
    for (uint32_t stalled : {SPI_SR_RXNE, SPI_SR_TXE, SPI_SR_TXE | SPI_SR_RXNE | SPI_SR_BSY})
    {
        const int previous = fake.resets;
        fake.SR = stalled;
        panel.fillScreen(42);
        assert(!panel.transferOk() && fake.resets == previous + 1);
        assert(spi.depth == 0 && pins[0] == HIGH && fake.CR1 == SPI_CR1_SPE);
        spi.words.clear();
        panel.fillRect(0, 0, 1, 1, 0x1234);
        assert(panel.transferOk());
        expect({column, 0, 0, row, 0, 0, pixels, 0x1234});
    }
}
