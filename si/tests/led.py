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
        if self.queue_events:
            self.start_stacks()
            self.call(self.symbols.get("mailbox_init", 0x279C))
            for i, name in enumerate((b"app_core", b"btmainstack")):
                self.write(0x7200, "12s", name)
                self.call(self.symbols.get("task_launch", 0x1E29986), 0x1DF0000 + 2 * i, 0x7200)
            task = self.call(self.symbols.get("task_find", 0x14EA), 0x7200)
            self.mailbox = self.call(self.symbols.get("mailbox_find", 0x1552), task)
            require(self.mailbox and self.read(self.mailbox + 60, "II") == (192, 4),
                    "Missing Bluetooth task queue")
        else:
            seed_scheduler(self)
        self.waveform = None

    def take_event(self):
        require(self.read(self.mailbox + 56, "I") == (1,), "Expected one event word")
        result = self.call(self.symbols.get("task_wait", 0x2646), 0x7200)
        require(result == 13 and self.read(self.mailbox + 56, "I") == (0,), "Event delivery")
        return self.read(0x7200, "I")[0]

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
