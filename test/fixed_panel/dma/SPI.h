#pragma once

#include <cstdint>
#include <cstddef>

struct Registers {
    uint32_t SR = 2, CR1 = 64, CR2 = 0, DR = 0;
    uint32_t CCR = 0, CNDTR = 0, ISR = 0, IFCR = 0;
    uintptr_t CMAR = 0, CPAR = 0;
};

inline Registers panel, dma, channel;
inline auto *SPI2 = &panel, *DMA1 = &dma, *DMA1_Channel5 = &channel;
struct SPIClass {
    Registers *Instance = SPI2;
    SPIClass *getHandle() { return this; }
};
constexpr uint32_t SPI_SR_TXE = 2, SPI_SR_BSY = 128, SPI_CR1_SPE = 64, SPI_CR2_TXDMAEN = 2;
constexpr uint32_t DMA_CCR_DIR = 16, DMA_CCR_MINC = 128, DMA_CCR_EN = 1, DMA_CCR_TCIE = 2, DMA_CCR_TEIE = 8;
constexpr uint32_t DMA_ISR_TCIF5 = 2, DMA_ISR_TEIF5 = 8, DMA_IFCR_CGIF5 = 1, DMA1_Channel5_IRQn = 5;

inline int resets;
inline void NVIC_ClearPendingIRQ(int) {}
inline void NVIC_DisableIRQ(int) {}
inline void NVIC_EnableIRQ(int) {}
inline void NVIC_SetPriority(int, int) {}
inline void __HAL_RCC_DMA1_CLK_ENABLE() {}
inline void __HAL_RCC_SPI2_FORCE_RESET() { ++resets; }
inline void __HAL_RCC_SPI2_RELEASE_RESET() {}
inline void __DMB() {}
void __SEV();
void __WFE();
uint32_t micros();
