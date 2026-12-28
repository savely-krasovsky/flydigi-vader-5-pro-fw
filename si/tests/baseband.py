"""Exchange memory shared by the link manager and BR/EDR radio."""

from addresses import at, field
from kernel import seed_scheduler
from machine import Machine, require

EXCHANGE = at("acl_tx_pool")
LINK = 0x18000
CONTROL = LINK + field("RadioLink.control")
USER = LINK + field("RadioLink.user")
FRAME = 0x18200
TX = LINK + field("RadioLink.tx")


class Radio(Machine):
    def __init__(self, **options):
        super().__init__(**options)
        seed_scheduler(self)
        self.write(LINK + field("RadioLink.frame"), "I", FRAME)
        for head in (CONTROL, USER):
            self.write(head, "II", head, head)
        self.reads = 0

    def mmio(self, address, width, write, value):
        require(address == 0x1CFC44 and not write and width == 4, "Radio exchange memory")
        self.reads += 1
        return EXCHANGE
