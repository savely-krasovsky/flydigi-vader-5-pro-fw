"""Check LE tables and track callback fields in the active Peripheral link."""

from addresses import at, field, size
from machine import require
from test_diff_le import RADIOS, SLOTS, RadioPair, le_radio, list_entries

CALLBACKS = at("le_link_callbacks")
FAILED = at("le_connection_failed")
APPLY_CHANNELS = at("le_apply_channels")

PROCEDURES = {at(name): name for name in (
    "feature_exchange", "terminate_link", "version_exchange", "refresh_encryption",
    "start_encryption", "refresh_reply", "start_reply", "length_exchange")}

# ReceiveAction and EventAction both start with two links and a callback.
ACTIONS = {
    field("LeLink.on_receive"): {at("le_narrow_window"): "le_narrow_window",
                                 APPLY_CHANNELS: "le_apply_channels"},
    field("LeLink.on_event"): {at("le_apply_update"): "le_apply_update",
                               APPLY_CHANNELS: "le_apply_channels"},
    field("LeLink.after_event"): {FAILED: "le_connection_failed",
                                  at("le_update_success"): "le_update_success",
                                  at("peripheral_update_complete"): "peripheral_update_complete"},
}


def check_tables(cpu):
    def functions(*names):
        return tuple(cpu.at(name) for name in names)

    require(cpu.load(at("le_worker_name"), 11) == b"link_layer\0", "LE worker name")
    require(cpu.read(at("advertiser_callbacks"), "3I") == (*functions("le_adv_received"), 0, 0),
            "LE advertising callbacks")
    require(cpu.read(CALLBACKS, "3I") ==
            functions("le_link_received", "le_link_sent", "le_link_event"),
            "LE connection callbacks")
    require(cpu.load(at("le_sleep_name"), 4) == b"ble\0", "LE power name")
    require(cpu.read(at("le_power_ops"), "9I") ==
            (*functions("le_sleep_name", "le_sleep_timeout", "le_sleep_prepare",
                        "le_sleep_suspend", "le_sleep_resume", "le_sleep_finish"), 0, 0, 0),
            "LE power operations")


class LinkLayerPair(RadioPair):
    timer_callbacks = {at(name): name for name in (
        "le_directed_timeout", "le_supervision_expired", "le_response_expired")}

    def __init__(self, elf, app, windows, model):
        super().__init__(elf, app, windows, model)
        for cpu in self.both:
            check_tables(cpu)
        # The size of a table includes the completion step. Compare every
        # halfword even when a peer response ends the procedure early.
        for address, symbol in PROCEDURES.items():
            require(self.factory.load(address, size(symbol)) ==
                    self.rebuilt.load(address, size(symbol)), symbol)

        self.pending = ([], [])
        for cpu, entries in zip(self.both, self.pending):
            def observe(entry, head, *_, cpu=cpu, entries=entries):
                # On the first received packet a window update is queued
                # and consumed inside the same interrupt. Its storage can
                # be released before the next RAM comparison.
                link, table = cpu.read(le_radio("context"), "II")
                offset = head-link
                if link and table == cpu.at(CALLBACKS) and offset in ACTIONS:
                    entries.append((entry, head, offset, cpu.physical(entry+8),
                                    cpu.read(entry+8, "I")[0]))

            cpu.observe_call("le_add_tail", observe)

    def check_actions(self):
        original, linked = self.pending
        require(len(original) == len(linked), "LE queued action count")
        for left, right in zip(original, linked):
            require(left[:4] == right[:4], "LE action allocation and queue")
            entry, _, offset, pointer, action = left
            target = ACTIONS[offset].get(action)
            if target:
                self.bind_pointer(entry+8, target)
                callback = self.bind_pointer(pointer, target).linked
            else:
                callback = action
            require(right[-1] == callback, "LE queued callback")
        original.clear()
        linked.clear()

    def bind_link(self, link):
        for index in range(5):
            pointer = link + field(f"LeLink.procedures[{index}].actions")
            actions, = self.factory.read(pointer, "I")
            if actions in PROCEDURES:
                self.bind_heap_pointer(pointer, PROCEDURES[actions])

    def check(self, name):
        self.check_actions()
        if self.relocated and self.factory.read(SLOTS, "I") == (RADIOS,):
            link, table = self.factory.read(le_radio("context"), "II")
            if link and table == CALLBACKS:
                self.bind_link(link)
            if name == "le_packet":
                for packet in list_entries(self.factory, le_radio("control")):
                    self.bind_pointer(packet + field("LePacket.sent"), "pause_data")
        super().check(name)
