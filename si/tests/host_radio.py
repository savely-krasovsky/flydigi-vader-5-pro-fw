"""Radio DMA for a Flashplay peer on a running PI32v2 scheduler."""

from struct import pack

from diff_dongle import boot_model, check_hci
from diff_le import RADIOS, SLOTS, list_entries
from diff_le_link import connect_payload
from diff_le_rx import RX_IRQ, descriptor, receive_buffer
from machine import DATA, FLASH, require

TX = RADIOS+384
ATT = 4


def input_notification(value):
    return pack("<HHBH", len(value)+3, ATT, 0x1B, 39)+value


def main_sample(axis):
    # Main transmits all six signed IMU words and sets button bits 12
    # and 13 when both raw triggers move in Flashplay mode.
    return pack("<5BIB6h2B", 77, axis, 26, 228, 63, 0x04AC3088, 0,
                -946, 695, -25, 451, -123, 252, 81, 44)


def direct_report(axis):
    # The direct report inverts gyro Y and packs -946 and -695 into
    # two consecutive 12-bit coordinates. The motion anchor is inactive.
    return input_notification(bytes((axis, 26, 228, 63, 0x88, 0x30, 81, 44, 4, 0xAC, 0)) +
                              bytes.fromhex("4e9cd4 000000 00 fe00"))


class Peripheral(boot_model()):
    def advertise(self):
        require(not any(FLASH <= pc < DATA for pc in self.hooks), "Application hook")
        self.launch(20, 1)
        trace = self.start_host(20, 1)
        check_hci(trace, 20, 1)
        require(self.read(SLOTS, "I") == (RADIOS,), "Active advertiser")
        self.tracking = True
        return trace

    def prepare_connect(self, peer, kind):
        advertiser, = self.read(RADIOS+472, "I")
        address = self.load(advertiser+5, 6)
        packet = receive_buffer(self, 1)
        descriptor(self, 1, 1, 5 | kind << 6, 34 << 8)
        self.store(packet+25, connect_payload(peer, address, 5))

    def prepare_rx(self, bank, llid, payload):
        packet = receive_buffer(self, bank)
        self.write(RADIOS+16, "H", bank)
        self.write(RADIOS+102+bank, "B", 1)
        descriptor(self, bank, 0x101, 0, len(payload) << 8 | llid)
        self.store(packet+25, payload)
        return packet+21

    def complete_tx(self, banks):
        for index in banks:
            self.write(RADIOS+100+index, "B", 1)

    def radio_interrupt(self):
        self.regs[20] = 1 << 8
        boundary = self.cpu.pc
        self.pulse(RX_IRQ)
        require(self.resume(self.cpu.pc, 50000, (boundary,)) == boundary, "LE ISR return")

    def l2cap_payload(self, packet):
        require(packet, "Empty TX bank")
        header, size = self.read(packet+12, "HB")
        require(header >> 4 & 3 == 2, "Expected a complete L2CAP message")
        data = self.load(packet+16, size)
        require(int.from_bytes(data[:2], "little")+4 == size, "L2CAP length")
        return data

    def tx_payload(self, bank):
        packet, = self.read(TX+4*bank, "I")
        return self.l2cap_payload(packet)

    def notifications(self):
        """Return both DMA banks followed by the queued single-fragment reports."""
        banks = self.read(TX, "II")
        packets = [tx for tx in banks if tx]
        packets.extend(list_entries(self, RADIOS+408))
        values = [self.l2cap_payload(tx) for tx in packets]
        require(all(len(data) == 27 for data in values), "Flashplay notification fragment")
        return values
