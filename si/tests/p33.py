"""BR23 P33 and RTC register banks behind the shared serial port."""

from machine import require

CONTROL, DATA = 0x1E3E08, 0x1E3E0C
READ, MASK, SET, WRITE = 0x80, 0x40, 0x20, 0
SELECT, BUSY, START, RTC = 1, 2, 16, 256


class P33:
    def __init__(self, observe):
        self.observe = observe
        self.regs = {}
        self.accesses = []
        self.frame = []
        self.control = self.data = self.busy = self.latency = 0

    def exchange(self):
        self.frame.append(self.data)
        require(len(self.frame) <= 3, "Overlong P33 transaction")
        self.busy = self.latency
        if len(self.frame) < 3:
            return
        header, low, value = self.frame
        address = (header & 3) << 8 | low
        if self.control & RTC:
            address |= 0x8000
        current = self.regs.get(address, 0)
        operation = header & ~3
        if operation == READ:
            require(value == 0x5E, "P33 read clock")
            self.data = current
        elif operation == MASK:
            self.regs[address] = current & value
        elif operation == SET:
            self.regs[address] = current | value
        elif operation == WRITE:
            self.regs[address] = value
        else:
            raise AssertionError(f"Invalid P33 operation {operation:#x}")
        self.observe(operation, address, value)

    def io(self, address, width, write, value):
        require(width == 4, "Narrow access to P33 SPI")
        if write:
            self.accesses.append((address, value))
        if address == DATA:
            require(self.control & SELECT and not self.busy, "P33 data outside transfer")
            if write:
                require(value <= 255, "Multibyte P33 data")
                self.data = value
            return self.data
        if write:
            require(not self.busy, "P33 control while busy")
            if self.control & SELECT and not value & SELECT:
                require(len(self.frame) == 3, "Short P33 transaction")
                self.frame.clear()
            self.control = value & ~START
            if value & START:
                require(value & SELECT, "P33 clock without select")
                self.exchange()
        elif self.busy:
            self.busy -= 1
            return self.control | BUSY
        return self.control
