"""Active Classic discovery, duplicate requests and both inquiry result formats."""

from addresses import field, size
from machine import require
from test_diff_classic_clock import CLOCK
from test_diff_classic_sleep import CLEAR
from test_diff_discovery import ALARM, CURRENT, DATA, INQUIRY, PEER, RX_EIR, event, setup
from test_diff_exchange import ALLOCATED, EXCHANGE


def result(pair, address, extended, rssi):
    ptr = pair.call("bt_malloc", 48, result=True) if extended else 0
    for cpu in pair.both:
        cpu.write(address, "BBBb6s", 1, extended, 2, rssi, PEER)
        cpu.write(address + field("InquiryResult.remote.peer.clock_offset"), "III", 0x2233,
                  0x123456, ptr)
        if ptr:
            cpu.store(ptr, bytes(range(48)))
    require(pair.call("inquiry_complete", address, result=True) == 0,
            "Inquiry result accepted")
    if extended:
        expected = bytes.fromhex("2f 3f 01") + PEER + bytes.fromhex("00 00 563412 3322")
        expected += bytes([rssi & 0xff]) + bytes(range(48))
    else:
        # The extra scalar before the class shifts both following fields.
        expected = bytes.fromhex("22 0f 01") + PEER + bytes.fromhex("00 00 000000 5634 33")
    require(event(pair) == expected, "Inquiry event fields")
    require(pair.factory.read(address + field("InquiryResult.eir"), "I") == (0,),
            "Inquiry extension released")


def test_inquiry(elf, app):
    pair = setup(elf, app)
    for lap, length, count, rssi in ((0x9e8b33, 1280, 1, -46), (0x9e8b00, 2560, 2, -127),
                                     (0x9e8b33, 0, 0, 20)):
        for cpu in pair.both:
            cpu.regs[CLOCK] = 250
            cpu.write(DATA, "I", lap)
        for _ in range(2):
            pair.call("radio_start_inquiry", DATA, length, count)
        item, = pair.factory.read(INQUIRY, "I")
        require(item and pair.factory.read(CURRENT, "I") == (item + field("Inquiry.activity"),),
                "Inquiry owns radio")
        require(pair.factory.read(item + field("Inquiry.timeout"), "I") == (250+length*1000//625,),
                "Inquiry timeout")
        require(pair.factory.regs[RX_EIR] == 0x80000000 | (item + field("Inquiry.eir")-EXCHANGE),
                "EIR destination")
        frame, = pair.factory.read(item + field("Inquiry.frame"), "I")
        require(pair.factory.load(frame, 6) == lap.to_bytes(6, "little"), "Zero-extended LAP")
        fhs = item + field("Inquiry.fhs") - EXCHANGE
        for buffer in ("rx_pointer", "lmp_rx_pointer"):
            require(pair.factory.read(frame + field(f"RadioFrame.{buffer}"), "HH") == (fhs, fhs),
                    "Shared inquiry FHS buffer")
        results = item + field("Inquiry.results")
        require(pair.factory.read(results, "II") == (results, results), "Empty results list")
        require(pair.factory.regs[ALARM] == 268, "Inquiry alarm")
        result(pair, item + field("Inquiry.result"), False, rssi)
        result(pair, item + field("Inquiry.result"), True, rssi)
        for cpu in pair.both:
            cpu.reads[CLOCK] = list(range(1000, 1010))
        pair.call("inquiry_complete", 0, result=True, budget=50000)
        require(event(pair) == b"\1\1\0", "Inquiry complete")
        require(pair.factory.read(ALLOCATED, "B") == (0,), "Inquiry frame released")
        for cpu in pair.both:
            cpu.reads.clear()
    replace_inquiry(pair)
    return pair.results()


def replace_inquiry(pair):
    # Cancelling the alarm can overlap an owner change. Only the old
    # activity is queued, while the replacement owns the response buffer.
    pair.call("radio_start_inquiry", DATA, 1280, 1)
    initial, = pair.factory.read(INQUIRY, "I")
    replacement = pair.call("bt_malloc", size("Inquiry"), result=True)
    pair.bind_request(INQUIRY, replacement)
    response = pair.call("bt_malloc", 48, result=True)
    switched = []
    for cpu in pair.both:
        cpu.store(replacement, cpu.load(initial, size("Inquiry")))
        for entry in (replacement + field("Inquiry.activity.entry"),
                      replacement + field("Inquiry.results")):
            cpu.write(entry, "II", entry, entry)
        cpu.write(replacement + field("Inquiry.result.eir"), "I", response)
        cpu.reads[CLOCK] = list(range(1000, 1010))

        def switch(address, width, write, value, cpu=cpu):
            if address == CLEAR and not write and cpu.read(INQUIRY, "I") == (initial,):
                switched.append(cpu)
                cpu.write(INQUIRY, "I", replacement)
            return cpu.mmio(address, width, write, value)

        cpu.cpu.set_mmio(switch)
    pair.call("radio_stop_inquiry", budget=50000)
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
    require(len(switched) == 2, "Inquiry owner changed in both runs")
    require(pair.factory.read(INQUIRY, "I") == (0,), "Inquiry stopped")
    require(pair.factory.read(CURRENT, "I") != (initial + field("Inquiry.activity"),),
            "Original activity removed")
    require(pair.factory.read(ALLOCATED, "B") == (0,), "Inquiry frame released")
    pair.call("bt_free", initial)
