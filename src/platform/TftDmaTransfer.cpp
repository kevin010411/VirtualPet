#include "platform/TftDmaTransfer.h"
#include "common/AppProfile.h"

#if defined(STM32F103xB)

namespace {
enum class Result : uint8_t { Pending, Complete, Failed };

constexpr uint32_t kBatchTimeoutUs = 20000;
volatile Result result = Result::Pending;
volatile uint32_t completedUs = 0;

bool waitForSpiIdle() {
    // DMA completes before the last word leaves the SPI shifter.
    for (uint32_t attempts = 4096; attempts != 0; --attempts)
        if ((SPI2->SR & (SPI_SR_TXE | SPI_SR_BSY)) == SPI_SR_TXE) return true;
    return false;
}
} // namespace

extern "C" void DMA1_Channel5_IRQHandler() {
    const uint32_t flags = DMA1->ISR;
    SPI2->CR2 &= ~SPI_CR2_TXDMAEN;
    DMA1_Channel5->CCR = 0;
    DMA1->IFCR = DMA_IFCR_CGIF5;

    const bool complete = (flags & DMA_ISR_TCIF5) && !(flags & DMA_ISR_TEIF5) && waitForSpiIdle();
#if defined(ARDUINO_GENERIC_F103C8TX)
    // TX-only DMA in full duplex leaves unread data. Clear OVR (DR then SR)
    // before the next byte transaction can observe a stale RXNE.
    (void)SPI2->DR;
    (void)SPI2->SR;
#endif
    if (ENABLE_TFT_FRAME_TIMING) completedUs = micros();
    result = complete ? Result::Complete : Result::Failed;
#if defined(ARDUINO_GENERIC_F103C8TX)
    __SEV(); // Keep completion latched even if the IRQ arrived just before WFE.
#endif
}

TftDmaTransfer::TftDmaTransfer(SPIClass *spi) {
    if (spi == nullptr || spi->getHandle()->Instance != SPI2) return;

    // STM32 SPI2_TX uses DMA1 channel 5, the same mapping as GD32 SPI1_TX / DMA0 channel 4.
    __HAL_RCC_DMA1_CLK_ENABLE();
    DMA1_Channel5->CCR = 0;
    DMA1->IFCR = DMA_IFCR_CGIF5;
    DMA1_Channel5->CPAR = reinterpret_cast<uintptr_t>(&SPI2->DR);
    NVIC_ClearPendingIRQ(DMA1_Channel5_IRQn);
    NVIC_SetPriority(DMA1_Channel5_IRQn, 3);
    NVIC_EnableIRQ(DMA1_Channel5_IRQn);

#if !defined(ARDUINO_GENERIC_F103C8TX)
    // Keep the Arduino transaction's clock/mode and transmit native RGB565
    // halfwords MSB-first, using the MOSI pin in one-line transmit mode.
    savedControl = SPI2->CR1;
    SPI2->CR1 = savedControl & ~SPI_CR1_SPE;
    SPI2->CR1 = (savedControl & ~(SPI_CR1_SPE | SPI_CR1_RXONLY)) |
                SPI_CR1_DFF | SPI_CR1_BIDIMODE | SPI_CR1_BIDIOE;
    SPI2->CR1 |= SPI_CR1_SPE;
#endif
    configured = true;
}

TftDmaTransfer::~TftDmaTransfer() {
    finish();
}

bool TftDmaTransfer::waitForBatch() {
    if (!pending) return true;
    while (result == Result::Pending && micros() - startedUs < kBatchTimeoutUs) {
#if defined(ARDUINO_GENERIC_F103C8TX)
        // SysTick wakes the thread for the timeout even when the DMA IRQ is lost.
        __WFE();
#endif
    }
    if (result != Result::Complete) return false;
    pending = false;
    if (ENABLE_TFT_FRAME_TIMING) elapsedUs += completedUs - startedUs;
    return true;
}

bool TftDmaTransfer::send(uint16_t *pixels, size_t count, bool wireOrder) {
#if defined(ARDUINO_GENERIC_F103C8TX)
    // Leave SPI2 in the same 8-bit mode as ST7735 commands.
    if (!wireOrder)
        for (size_t i = 0; i < count; ++i)
            pixels[i] = __builtin_bswap16(pixels[i]);
    count *= 2;
    constexpr uint32_t width = 0;
#else
    (void)wireOrder;
    constexpr uint32_t width = DMA_CCR_PSIZE_0 | DMA_CCR_MSIZE_0;
#endif
    if (!waitForBatch()) return false;
    DMA1_Channel5->CMAR = reinterpret_cast<uintptr_t>(pixels);
    DMA1_Channel5->CNDTR = count;
    result = Result::Pending;
    pending = true;
    __DMB();
    startedUs = micros();
    DMA1_Channel5->CCR = DMA_CCR_DIR | DMA_CCR_MINC | width | DMA_CCR_TCIE | DMA_CCR_TEIE | DMA_CCR_EN;
    SPI2->CR2 |= SPI_CR2_TXDMAEN;
    return true;
}

bool TftDmaTransfer::finish() {
    if (!configured) return true;
    const bool complete = waitForBatch();
    NVIC_DisableIRQ(DMA1_Channel5_IRQn);
    SPI2->CR2 &= ~SPI_CR2_TXDMAEN;
    DMA1_Channel5->CCR = 0;
    DMA1->IFCR = DMA_IFCR_CGIF5;
    NVIC_ClearPendingIRQ(DMA1_Channel5_IRQn);
    const bool idle = waitForSpiIdle();
#if defined(ARDUINO_GENERIC_F103C8TX)
    if (!complete || !idle) {
        const uint32_t control = SPI2->CR1;
        __HAL_RCC_SPI2_FORCE_RESET();
        __HAL_RCC_SPI2_RELEASE_RESET();
        SPI2->CR1 = control & ~SPI_CR1_SPE;
        SPI2->CR1 = control;
    }
#else
    SPI2->CR1 &= ~SPI_CR1_SPE;
    SPI2->CR1 = savedControl & ~SPI_CR1_SPE;
    SPI2->CR1 = savedControl;
#endif
    configured = false;
    return complete && idle;
}

#endif
