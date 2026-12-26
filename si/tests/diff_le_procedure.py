"""LE control procedure steps, response handling and timer ownership."""

from diff_le import LAYER, PAYLOAD, RADIOS
from diff_le_link import link_pair, new_link
from machine import require
from timers import NORMAL, timers

ACTIONS, PACKET = PAYLOAD, PAYLOAD+64
HANDLE = 0x50


def setup(elf, app):
    pair = link_pair(elf, app)
    link = new_link(pair)
    for cpu in pair.both:
        cpu.write(0x4D5F, "B", 0x20)
        cpu.write(0x4E04, "B", 0x0C)
        cpu.write(link+52, "B", 7)
        cpu.write(link+114, "H", 4)
        cpu.write(PACKET+25, "9B", 12, 9, 0x34, 0x12, 0x67, 0x45, 6, 7, 8)
    return pair, link


def install(pair, link, actions, step=0):
    index, = pair.factory.read(link+104, "B")
    for cpu in pair.both:
        cpu.write(link+64+index*8, "IB", ACTIONS, step)
        cpu.write(ACTIONS, "H"*len(actions), *actions)
        cpu.write(RADIOS+500, "BB", 1, 1)
    return index


def compare(elf, app):
    pair, link = setup(elf, app)

    def check_result(index):
        require(pair.factory.read(link+104, "B") == ((index+1) % 5,), "Procedure queue wrap")
        require(pair.factory.read(link+64+index*8, "I") == (0,), "Procedure retained")
        require(pair.factory.events == pair.rebuilt.events, "HCI completion")

    for completion in range(16):
        index = install(pair, link, ((completion << 8) | 255,))
        for cpu in pair.both:
            cpu.write(link+52, "B", 7)
        pair.call("le_finish_procedure", 0x1E1AD66, link, PACKET, 0, budget=25000)
        check_result(index)
        if completion == 8:
            require(pair.factory.events == [(4, bytes.fromhex("0c080050000934126745"))],
                    "Remote version event")
        if completion in (0, 1, 6, 7):
            event = pair.call("packet_pop", 0x1E0E8DE, LAYER+44, result=True)
            require(event and pair.factory.read(event+2, "B") == (3 if completion < 2 else 4,),
                    "LE procedure subevent")
            pair.call("packet_release", 0x1E0E4FE, event)

    for cpu in pair.both:
        cpu.write(link+52, "B", 7)
    pair.call("le_link_event", 0x1E1AB96, link, 3, budget=15000)
    pair.call("le_link_event", 0x1E1AB96, link, 4, budget=15000)
    for response in (0x4007, 0x400d, 0x4011, 0x4006):
        index = install(pair, link, (5, 0x4006, 0x8000, 0x0bff))
        pair.call("le_control_action", 0x1E1AEE6, 5, link, 0)
        for cpu in pair.both:
            cpu.write(PACKET+25, "BBB", response & 255, 5, 0x1A)
        pair.call("le_control_action", 0x1E1AEE6, response, link, PACKET)
        if response == 0x4006:
            pair.call("le_control_action", 0x1E1AEE6, 0x8000, link, 0)
        check_result(index)
        if response != 0x4006:
            require(pair.factory.read(RADIOS+500, "BB") == (0, 0), "Early completion")
    pair.call("le_control_action", 0x1E1AEE6, 0x8000, link, 0)
    pair.call("le_response_expired", 0x1E1AEC8, 0)
    index = install(pair, link, (2, 0x8000, 0x0eff), 1)
    pair.call("le_start_response_timer", 0x1E1C004, link)
    timer, = timers(pair.factory, NORMAL)
    require(pair.factory.read(timer+8, "II") == (0x1E1AEC8, link), "Response callback")
    require(pair.factory.read(timer+24, "I") == (40000,), "LL timeout interval")
    pair.call("le_response_expired", 0x1E1AEC8, link, budget=20000)
    check_result(index)
    require(pair.factory.events == [(4, bytes.fromhex("050400500022"))], "Response timeout")
    require(pair.factory.read(link+244, "I") == (0,), "Response timer not cancelled")
    pair.call("le_close", 0x1E1B26C, link, budget=30000)
    return pair.results()
