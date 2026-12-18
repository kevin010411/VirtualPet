#pragma once
#include <cassert>

constexpr uint32_t SPI_SR_TXE = 2, SPI_SR_RXNE = 1, SPI_SR_BSY = 128, SPI_CR1_SPE = 64;
struct FakeSpi
{
    uint32_t SR = 3, CR1 = SPI_CR1_SPE;
    int resets = 0;
    SPIClass *bus = nullptr;
    int highByte = -1;
    int transmitted = 0, stallAt = 0;
    uint32_t stalledStatus = 0;
};
inline FakeSpi fake;
inline FakeSpi *SPI2 = &fake;

inline void LL_SPI_TransmitData8(FakeSpi *port, uint8_t byte)
{
    assert(!pins[0] && port->bus->depth == 1);
    if (++port->transmitted == port->stallAt) port->SR = port->stalledStatus;
    if (!pins[1]) port->bus->words.push_back(0x10000 + byte);
    else if (port->highByte < 0) port->highByte = byte;
    else
    {
        port->bus->words.push_back(256 * port->highByte + byte);
        port->highByte = -1;
    }
}
inline uint8_t LL_SPI_ReceiveData8(FakeSpi *) { return 0; }
inline void __HAL_RCC_SPI2_FORCE_RESET()
{
    assert(pins[0] && !fake.bus->depth);
    ++fake.resets;
    fake.highByte = -1;
    fake.CR1 = 0;
}
inline void __HAL_RCC_SPI2_RELEASE_RESET() { fake.SR = 3; }
