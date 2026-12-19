#include "platform/TftDmaTransfer.h"
#include <cassert>

extern "C" void DMA1_Channel5_IRQHandler();
static uint32_t now, interruptAt;
static bool event;
static unsigned waits, reads;

void __SEV() { event = true; }
void __WFE() {
    assert(++waits <= 21);
    if (!event) now += 1000; // SysTick
    event = false;
}

uint32_t micros() {
    assert(++reads < 32); // A spin without WFE must fail instead of hanging the test.
    // Deliver the IRQ after the pending check, immediately before WFE.
    if (channel.CCR && now == interruptAt) DMA1_Channel5_IRQHandler();
    return now;
}

static void transfer(uint32_t flags, unsigned delay, bool success) {
    SPIClass bus;
    uint16_t pixels[] = {0x1234};
    event = false;
    waits = reads = 0;
    const int before = resets;
    now = UINT32_MAX - 500;
    interruptAt = now + delay;
    dma.ISR = flags;
    TftDmaTransfer batch(&bus);
    assert(batch.send(pixels, 1));
    assert(channel.CNDTR == 2 && pixels[0] == 0x3412);
    assert(batch.finish() == success);
    assert(waits > 0 && !event);
    assert(now == UINT32_MAX - 500 + (delay < 20000 ? delay : 20000));
    assert(resets == before + !success && !channel.CCR && !panel.CR2);
    if (success && ENABLE_TFT_FRAME_TIMING) assert(batch.transferUs() == delay);
}

int main() {
    transfer(DMA_ISR_TCIF5, 0, true);
    transfer(DMA_ISR_TCIF5 | DMA_ISR_TEIF5, 1000, false);
    transfer(0, 25000, false);
    transfer(DMA_ISR_TCIF5, 2000, true);
}
