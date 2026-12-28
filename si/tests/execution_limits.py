"""Inspect the factory control flow independently of the execution report.

Assume normal entry points, intact return addresses and valid RTOS frames.
An injected return from an assertion is outside that model.
"""

from collections import defaultdict

from pi32v2_emu.encoding import TABLE

from factory_code import REGIONS, branch_target, instructions
from machine import DATA, FLASH, STRCMP, require
from trace_slots import byte_ranges


# CPU addresses and lengths. The assumptions behind these branches are
# documented in research/coverage.md. Keep each disjoint fragment explicit,
# including instructions between clock tests that *are* executed.
FIXED_PATHS = {
    "clock_names": (
        (0x1E0350A, 110), (0x1E03580, 2), (0x1E2C4D2, 102),
        (0x1E2EBF6, 108), (0x1E2EC6A, 2), (0x1E2E8A4, 108), (0x1E2E918, 2),
        (0x1E2EA94, 104), (0x1E2EB00, 6), (0x1E2EB26, 110),
        (0x73C, 108), (0x7B0, 2), (0x1E0C7E2, 72), (0x1E2A8DE, 68),
        (0x1E0CA28, 68), (0x1E02882, 50),
    ),
    "nonblocking_queue": ((0x1DC0, 160), (0x1EB0, 10)),
    "empty_registries": (
        (0x1E2C764, 4), (0x1E2C77A, 4), (0x1E2C790, 4),
        (0x1E2A796, 28), (0x1E2949C, 2), (0x1E294A2, 50),
    ),
    "heap_adjustments": (
        (0x1E2E46E, 4), (0x1E2E4A2, 60),
        (0x1E2E2F2, 14), (0x1E2E30A, 6), (0x1E2E31C, 36),
    ),
    "wake_pins": ((0x1E0B00C, 6), (0x1E0B0DE, 6)),
    "home_input": ((0x1E02F22, 12), (0x1E0B646, 14)),
    "power_off": ((0x1E0C19C, 2),),
    "direction": ((0x1E09340, 4), (0x1E094C8, 4)),
    "channel_selector": ((0x1E11CF4, 10),),
    "inquiry_action": ((0x1E24F86, 10),),
    "sector_ready": ((0x1E01332, 6), (0x1E01412, 6)),
    "mmu_base": ((0xDBC, 2),),
    "acl_audio_flag": ((0x1E1F4FE, 2),),
    "pool_alignment": ((0x1E0EDDE, 4), (0x1E18CC2, 4), (0x1E1BFD4, 4), (0x1E18120, 4)),
    # Only the redundant call is counted here. The following guard is
    # accounted for separately alongside all other assertion guards.
    "le_allocator": (
        (0x1E0E62C, 4), (0x1E1A91E, 4), (0x1E1AC6A, 4),
        (0x1E1AC8E, 4), (0x1E1C238, 4), (0x1E1C3A4, 4),
    ),
    "transmit_allocator": ((0x1E1CCB4, 4), (0x1E1CCF6, 4)),
    "task_name": ((0x1E2A1B8, 2), (0x1E2AB9E, 2)),
    "device_name": ((0x1E29A4A, 2),),
    "usb_mode": ((0x1E019D8, 2),),
    "rumble_frequency": ((0x1E0552C, 2),),
}


# Only the call itself is attributed to a data invariant. Its two-byte
# guard is already counted after the nonreturning assertion handler.
PACKET_ASSERTIONS = {
    "hci_packet_size": 0x1E17E24,
    "le_response_size": 0x1E1B4E8,
    "afh_ownership": 0x1E22942,
    "tws_header_type": 0x1E29020,
}


def file_offset(pc):
    return pc - FLASH if pc >= FLASH else DATA - FLASH + pc


def clock_skip(cpu, pc):
    """Return the span skipped by a strcmp of a clock name with itself."""
    # MOV encodes the source in the high nibble and destination in the low.
    left, right = (cpu.peek(at, 2)[0] for at in (pc - 8, pc - 6))
    require(cpu.decode(pc - 8) == cpu.decode(pc - 6) == ("mov.rr", 2) and
            left & 15 == 0 and right & 15 == 1 and left >> 4 == right >> 4,
            f"Clock name arguments at {pc:#x}")
    # app_core loads a pointer in r5 before testing the return value in r0.
    if cpu.decode(pc) == ("li.u32", 6):
        require(cpu.peek(pc, 2)[0] & 15 == 5, f"Clock rate load at {pc:#x}")
        pc += 6
    kind, size = cpu.decode(pc)
    raw = cpu.peek(pc, size)
    require(kind == "beqz" and raw[0] & 7 == 0, f"Clock name branch at {pc:#x}")
    start = pc + size
    return start, branch_target(pc, TABLE[kind], raw) - start


def reviewed_ranges(cpu):
    """Yield (reason, factory file offset, length) before filtering by trace."""
    ops = {}
    incoming = defaultdict(set)
    returns = defaultdict(list)
    for lo, hi, _ in REGIONS:
        for pc, kind, size, following, cases in instructions(cpu, lo, hi):
            ops[pc] = kind
            for target in cases:
                incoming[target].add(pc)
            form = TABLE[kind]
            syntax = form["syntax"]
            if syntax.endswith(("call {n}", "goto {n}")):
                target = branch_target(pc, form, cpu.peek(pc, size))
                incoming[target].add(pc)
                if syntax == "call {n}":
                    returns[target].append(following)

    def isolated(pc, size=2):
        for slot in range(pc, pc + size, 2):
            require(not incoming[slot] - {slot}, f"Other entry to {slot:#x}")
        return file_offset(pc)

    def spin(pc):
        require(ops[pc] == "goto.s" and incoming[pc] == {pc}, f"Spin at {pc:#x}")

    # cpu_assert_debug calls interrupt_lock, then spins with no exit.
    require(0x1E003B0 in returns[0xD5E] and ops[0x1E003AC] == "call.l",
            "Assertion handler lock")
    spin(0x1E003B0)
    # context_start restores the selected frame and ends in RTI.
    require([ops[pc] for pc in (0x1E2ECAC, 0x1E2ECB0, 0x1E2ECB2, 0x1E2ECB6, 0x1E2ECB8)]
            == ["mov.sr_r", "pop.srl", "pop.rmask", "sti", "rti"], "First task restore")
    for entry, name, count in ((0x1E003AC, "cpu_assert_debug", 109),
                               (0x1E2EC8A, "context_start", 1)):
        require(len(returns[entry]) == count, f"Call sites for {name}")
        for pc in returns[entry]:
            spin(pc)
            yield name, isolated(pc), 2

    # A successful RTI transfers control to the first task. The diagnostic
    # after RTI is tested separately in test_context, with a synthetic entry.
    spin(0x1E2ECD2)
    yield "after_rti", isolated(0x1E2ECBA, 26), 26

    # Trailing RAM guards and the word aligning scheduler_suspend.
    for pc, before, after in ((0xD6E, "rts", "goto.s"), (0xD84, "rts", "goto.s"),
                              (0xF88, "rti", "rts"), (0x11EE, "rts", "nop")):
        require((ops[pc-2], ops[pc]) == (before, after), f"RAM guard at {pc:#x}")
        if after == "goto.s":
            spin(pc)
        yield "ram_tail", isolated(pc), 2

    # The two empty reset regions load r2 = 0 and shift it before REP.
    # REP zero skips the whole body in the emulator.
    for pc, size in ((0x1E000EA, 4), (0x1E0011E, 2)):
        require((ops[pc-10], ops[pc-4], ops[pc-2]) == ("li.u32", "lsr.rri", "rep"),
                f"Reset count at {pc:#x}")
        load, shift, repeat = (cpu.peek(addr, 2)[0] for addr in (pc-10, pc-4, pc-2))
        require(load & 15 == 2 and cpu.peek(pc-8, 4) == bytes(4) and
                shift & 7 == (shift >> 4) & 7 == repeat & 15 == 2 and
                2 * ((repeat >> 4) + 1) == size, f"Empty reset region at {pc:#x}")
        isolated(pc - 4)
        require(incoming[pc-2] == {pc+size}, f"Reset loop at {pc:#x}")
        yield "empty_reset", isolated(pc, size), size

    # Check the eleven inlined name lookups against the original ROM calls.
    for pc in (0x1E03508, 0x1E2C4CA, 0x1E2EBF4, 0x1E2E8A2, 0x1E2EA92,
               0x1E2EB24, 0x73A, 0x1E0C7E0, 0x1E2A8DC, 0x1E0CA26, 0x1E02880):
        require(pc - 8 in ops and ops[pc - 4] == "call.l" and pc in returns[STRCMP],
                f"Clock name comparison at {pc:#x}")
        start, size = clock_skip(cpu, pc)
        isolated(pc - 6, start - (pc - 6))
        require((start, size) in FIXED_PATHS["clock_names"], f"Clock name skip at {pc:#x}")
    for name, pc in PACKET_ASSERTIONS.items():
        require(ops[pc] == "call.l" and pc + 4 in returns[0x1E003AC],
                f"Assertion for {name} at {pc:#x}")
        yield name, file_offset(pc), 4
    for name, spans in FIXED_PATHS.items():
        for pc, size in spans:
            require(pc in ops and pc + size in ops, f"Instruction boundaries for {name} at {pc:#x}")
            yield name, file_offset(pc), size


def classify(mapped, visited, annotations):
    """Partition missed bytes. A trace always takes priority over an annotation."""
    require(visited <= mapped, "Traced bytes outside the instruction map")
    reviewed = set()
    groups = defaultdict(set)
    for name, start, length in annotations:
        require(length > 0 and not (start | length) & 1, f"Invalid {name} range")
        offsets = set(range(start, start + length))
        require(offsets <= mapped, f"{name} outside the instruction map at {start:#x}")
        require(offsets.isdisjoint(reviewed), f"Overlapping {name} at {start:#x}")
        reviewed.update(offsets)
        groups[name].update(offsets)
    other = mapped - visited - reviewed
    return dict(
        reasons={name: dict(bytes=len(group - visited), ranges=byte_ranges(group - visited),
                            observed=byte_ranges(group & visited))
                 for name, group in groups.items()},
        reviewed_bytes=len(reviewed - visited),
        other_bytes=len(other), other_ranges=byte_ranges(other),
    )
