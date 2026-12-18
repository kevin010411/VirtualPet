#include "platform/FixedPanel.h"
#include <stm32f1xx_ll_spi.h>
#include <cstdio>

int main()
{
    SPIClass bus;
    fake.bus = &bus;
    FixedPanel panel(&bus, 0, 1, -1);
    panel.fillRect(0, 0, 8, 8, 0x1234);
    const auto expected = bus.words;
    const int bytes = fake.transmitted;
    assert(bytes == 11 + 8*8*2);
    int cases = 0;
    for (const auto status : {SPI_SR_TXE, SPI_SR_RXNE, SPI_SR_TXE | SPI_SR_RXNE | SPI_SR_BSY})
    {
        // Missing TXE is observed before the next byte, RXNE/BSY on this byte.
        for (int i = 1; i <= bytes - (status == SPI_SR_RXNE); ++i)
        {
            bus.words.clear();
            fake.stallAt = fake.transmitted + i;
            fake.stalledStatus = status;
            panel.fillRect(0, 0, 8, 8, 0x1234);
            ++cases;
            assert(!panel.transferOk() && fake.resets == cases);
            assert(bus.depth == 0 && pins[0] == HIGH && fake.CR1 == SPI_CR1_SPE);
            bus.words.clear();
            panel.fillRect(0, 0, 8, 8, 0x1234);
            assert(panel.transferOk() && bus.words == expected);
        }
    }
    printf("[PASS] %d mid-command/pixel stalls, clean release and exact next transfer\n", cases);
}
