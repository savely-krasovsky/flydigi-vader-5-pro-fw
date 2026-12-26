"""SPI2 byte and DMA completion, with an observable RTOS boundary."""

from bus import Bus, LED_SPI, PENDING
from machine import VECTORS, require

READY = 0x7B5C
LED_IRQ = 44
LED_DMA = 0x6C40
LED_HANDLER = 0x1E0492A


class Lights(Bus):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.hook(0x2424, self.create)
        self.hook(0x2442, self.wait)
        self.hook(0x1EF2, self.post_ready)
        self.waveform = None
        self.wait_result = 0

    def create(self, sem, count, *_):
        require(sem == READY, "Wrong LED semaphore")
        self.event("create", count)

    def wait(self, sem, ticks, *_):
        require(sem == READY, "Wrong LED semaphore")
        self.event("wait", ticks, self.cpu.peek(LED_DMA, 241))
        return self.wait_result

    def post_ready(self, sem, *_):
        require(sem == READY, "Wrong LED semaphore")
        self.event("ready", self.regs[LED_SPI])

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
