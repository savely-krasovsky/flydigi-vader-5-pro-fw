"""Check LE tables and track callback fields in the active Peripheral link."""

from diff_le import RADIOS, SLOTS, RadioPair, list_entries
from machine import require

CALLBACKS = 0x1E1A898
FAILED = 0x1E1AACE
APPLY_CHANNELS = 0x1E1AA40

# Table size includes the completion step. Compare every halfword even
# when a peer response ends the procedure early.
PROCEDURES = {
    0x1E1A8A8: ("feature_exchange", 6),
    0x1E1A8AE: ("terminate_link", 6),
    0x1E1A8B4: ("version_exchange", 6),
    0x1E1A8BA: ("refresh_encryption", 20),
    0x1E1A8CE: ("start_encryption", 12),
    0x1E1A8DA: ("refresh_reply", 8),
    0x1E1A8E2: ("start_reply", 8),
    0x1E1A8EA: ("length_exchange", 6),
}


# ReceiveAction and EventAction both start with two links and a callback.
ACTIONS = {
    220: {0x1E1AA64: "le_narrow_window", APPLY_CHANNELS: "le_apply_channels"},
    228: {0x1E1A924: "le_apply_update", APPLY_CHANNELS: "le_apply_channels"},
    236: {FAILED: "le_connection_failed", 0x1E1AA3A: "le_update_success",
          0x1E1B9A8: "peripheral_update_complete"},
}


def check_tables(cpu, relocated):
    def target(name, original):
        return cpu.symbols[name] if relocated else original

    require(cpu.load(target("le_worker_name", 0x1E148E7), 11) == b"link_layer\0", "LE worker name")
    advertising = target("advertiser_callbacks", 0x1E1A8F0)
    connected = target("le_link_callbacks", CALLBACKS)
    power = target("le_power_ops", 0x1E1850C)
    sleep_name = target("le_sleep_name", 0x1E16407)
    require(cpu.read(advertising, "3I") == (target("le_adv_received", 0x1E1BDAA), 0, 0),
            "LE advertising callbacks")
    require(cpu.read(connected, "3I") == (target("le_link_received", 0x1E1AAD2),
                                            target("le_link_sent", 0x1E1AB6C),
                                            target("le_link_event", 0x1E1AB96)),
            "LE connection callbacks")
    require(cpu.load(sleep_name, 4) == b"ble\0", "LE power name")
    require(cpu.read(power, "9I") ==
            (sleep_name, target("le_sleep_timeout", 0x1E19406),
             target("le_sleep_prepare", 0x1E194B8), target("le_sleep_suspend", 0x1E194E8),
             target("le_sleep_resume", 0x1E19584), target("le_sleep_finish", 0x1E196FE), 0, 0, 0),
            "LE power operations")


class LinkLayerPair(RadioPair):
    timer_callbacks = {0x1E1BB36: "le_directed_timeout", 0x1E1AC18: "le_supervision_expired",
                       0x1E1AEC8: "le_response_expired"}

    def __init__(self, elf, app, windows, model):
        super().__init__(elf, app, windows, model)
        check_tables(self.factory, False)
        check_tables(self.rebuilt, self.relocated)
        for original, (symbol, size) in PROCEDURES.items():
            linked = self.address(original, symbol).linked
            require(self.factory.load(original, size) == self.rebuilt.load(linked, size), symbol)

        self.pending = ([], [])
        for cpu, entries in zip(self.both, self.pending):
            def observe(entry, head, *_, cpu=cpu, entries=entries):
                # On the first received packet a window update is queued
                # and consumed inside the same interrupt. Its storage can
                # be released before the next RAM comparison.
                link, table = cpu.read(RADIOS+472, "II")
                offset = head-link
                callbacks = cpu.symbols.get("le_link_callbacks", CALLBACKS)
                if link and table == callbacks and offset in ACTIONS:
                    entries.append((entry, head, offset, cpu.physical(entry+8),
                                    cpu.read(entry+8, "I")[0]))

            cpu.observe_call(cpu.symbols.get("le_add_tail", 0x1E0E632), observe)

    def check_actions(self):
        original, linked = self.pending
        require(len(original) == len(linked), "LE queued action count")
        for left, right in zip(original, linked):
            require(left[:4] == right[:4], "LE action allocation and queue")
            entry, _, offset, field, action = left
            target = ACTIONS[offset].get(action)
            if target:
                self.bind_pointer(entry+8, action, target)
                callback = self.bind_pointer(field, action, target).linked
            else:
                callback = action
            require(right[-1] == callback, "LE queued callback")
        original.clear()
        linked.clear()

    def bind_link(self, link):
        for index in range(5):
            field = link+64+8*index
            actions, = self.factory.read(field, "I")
            if actions in PROCEDURES:
                self.bind_heap_pointer(field, actions, PROCEDURES[actions][0])

    def check(self, name):
        self.check_actions()
        if self.relocated and self.factory.read(SLOTS, "I") == (RADIOS,):
            link, table = self.factory.read(RADIOS+472, "II")
            if link and table == CALLBACKS:
                self.bind_link(link)
            if name == "le_packet":
                for packet in list_entries(self.factory, RADIOS+400):
                    self.bind_pointer(packet+8, 0x1E1B9B0, "pause_data")
        super().check(name)
