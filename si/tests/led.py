"""SPI2 byte and DMA completion, using target-side RTOS synchronization."""

from bus import Bus, LED_SPI, PENDING
from machine import VECTORS, require
from kernel import seed_scheduler

READY = 0x7B5C
LED_IRQ = 44
LED_DMA = 0x6C40
LED_HANDLER = 0x1E0492A


class Lights(Bus):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.tasks = seed_scheduler(self)
        self.waveform = None

    @property
    def tokens(self):
        return self.read(READY + 56, "I")[0]

    def mmio(self, address, width, write, value):
        result = super().mmio(address, width, write, value)
        if write and address == LED_SPI + 8:
            self.regs[LED_SPI] |= PENDING
        if write and address == LED_SPI + 16:
            addr = self.regs[LED_SPI + 12]
            require(addr == LED_DMA and value == 241, "LED DMA range")
            self.waveform = self.cpu.peek(addr, value)
            self.io.append(("led", self.waveform))
        return result

    def start_leds(self):
        self.call(self.symbols.get("led_start", 0x1E02AC4))
        handler = self.read(VECTORS + 4 * LED_IRQ, "I")[0]
        require(handler == self.symbols.get("led_irq", LED_HANDLER), "LED vector")

    def finish_leds(self, pending=True):
        if pending:
            self.regs[LED_SPI] |= PENDING
        self.interrupt(LED_IRQ)
