"""SPI2 byte and DMA completion, using target-side RTOS synchronization."""

from addresses import at, field
from board import controller
from bus import Bus, LED_SPI, PENDING
from kernel import seed_scheduler
from machine import VECTORS, require

READY = controller("led_ready")
LED_IRQ = 44
LED_DMA = at("led_dma")
WORDS = 0x7200


class Lights(Bus):
    def __init__(self, **kwargs):
        self.priming = False
        self.delay_reads = self.busy_reads = 0
        super().__init__(**kwargs)
        self.waveform = None
        self.start_workers()

    def start_workers(self):
        if self.queue_events:
            self.start_stacks()
            self.call("mailbox_init")
            for i, name in enumerate((b"app_core", b"btmainstack")):
                self.write(WORDS, "12s", name)
                self.call("task_create", 0x1DF0000 + 2 * i, 0, WORDS)
            task = self.call("xTaskGetHandle", WORDS)
            self.mailbox = self.call("mailbox_find", task)
            require(self.mailbox and
                    self.read(self.mailbox + field("Queue.capacity"), "II") == (192, 4),
                    "Missing Bluetooth task queue")
        else:
            seed_scheduler(self)

    def take_event(self):
        count = self.mailbox + field("Queue.count")
        require(self.read(count, "I") == (1,), "Expected one event word")
        result = self.call("task_wait", WORDS)
        require(result == 13 and self.read(count, "I") == (0,), "Event delivery")
        return self.read(WORDS, "I")[0]

    @property
    def tokens(self):
        return self.read(READY + field("Queue.count"), "I")[0]

    def mmio(self, address, width, write, value):
        if self.priming and address == LED_SPI and not write:
            if self.busy_reads < self.delay_reads:
                # Count a long wait without retaining a million identical reads.
                self.busy_reads += 1
                return self.regs[LED_SPI]
            self.priming = False
            self.regs[LED_SPI] |= PENDING
        result = super().mmio(address, width, write, value)
        if write and address == LED_SPI + 8:
            self.priming = True
            self.busy_reads = 0
        if write and address == LED_SPI + 16:
            addr = self.regs[LED_SPI + 12]
            require(addr == self.at(LED_DMA) and value == 241, "LED DMA range")
            self.waveform = self.cpu.peek(addr, value)
            self.io.append(("led", self.waveform))
        return result

    def start_leds(self, delay_reads=0):
        self.priming = False
        self.delay_reads = delay_reads
        self.call("led_start", budget=5000 + delay_reads * 6)
        handler = self.read(VECTORS + 4 * LED_IRQ, "I")[0]
        require(handler == self.symbols["led_irq"], "LED vector")

    def finish_leds(self, pending=True):
        if pending:
            self.regs[LED_SPI] |= PENDING
        self.interrupt(LED_IRQ)
