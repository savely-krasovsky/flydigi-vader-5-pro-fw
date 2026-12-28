"""Schedule the inlined input, motion, NFC and track updates from gamepad_service."""

from copy import copy

from .lto_assembly import Op


# Normalized symbolic input from the PI32v2 LTO code generator.
CLANG_INPUT = "0edc8f3c7b6b31cb5b1ca2425d5076ab4b980fa77afb1a6b6444c7f69d41ea14"


def rumble(f):
    """Materialize the override offset only on the conditional clear."""
    clear = f.blocks[56]
    clear[3].replace("r0+r9", "r9+r0")
    clear[5], clear[6] = clear[6], clear[5]
    for op in clear[6:9]:
        op.registers({0: 1, 1: 0})


def buttons(f):
    """Keep the chord, its latch and the two byte columns live during dispatch."""
    f.registers(203, 230, {5: 8, 10: 5, 8: 12, 13: 10, 12: 13})

    # The next loop carries a bit number and a source in lockstep, both
    # from zero to 31. Use the source byte for the mapping_press argument.
    b = f.blocks
    key = {6: 4, 7: 6, 8: 11, 5: 8, 10: 5, 11: 10, 4: 7}
    for op in b[230][1:]:
        op.registers(key)
    f.registers(232, 238, key)
    b[238][0].registers(key)
    b[236][5].replace("r0 = r7", "r0 = r4.b0 (u)")


def nfc(f):
    """Advance the payload in its original register and count down in r4."""
    b = f.blocks
    cursor, count, narrow = b[271][32:35]
    cursor.replace("r4 = r7 +", "r7 +=")
    count.replace("r5 +=", "r4 = r5 +")
    narrow.registers({7: 4, 5: 4})
    f.registers(274, 278, {4: 7, 7: 4})
    b[282][4].replace("r5 + r3", "r3 + r5")


def motion(f):
    """Separate the rate pair from the free-track and binding cursors."""
    b = f.blocks
    rates = {10: 5, 5: 8}
    f.registers(340, 341, rates)
    for label in (392, 402, 405):
        for op in b[label]:
            op.registers(rates)
    b[406][7].registers(rates)
    f.registers(352, 360, {8: 10, 6: 7, 7: 6})

    # An empty binding reuses the zero carried by r10 for the origin.
    # Publish zero vertical motion in r3 and clear the active flag in r4.
    b[360][0].registers({7: 6})
    b[360][1].registers({4: 3})
    b[360][3].registers({10: 4})

    # Preserve the low half of the stick delta in parallel with reading Y.
    # Read X before committing the vertical sum to the local scratch pair.
    add, store, y, x = b[406][10:14]
    narrow = Op("r4 = r0.l (u)  #", add.location)
    add.replace("r8 = r0 + r3", "r3 += r4")
    b[406][10:14] = [narrow, y, x, add, store.registers({8: 3})]

    # Carry Y through the suppression scan and the left-stick fallback.
    f.registers(407, 412, {3: 5, 5: 6})
    f.registers(413, 417, {8: 3})


def tracks(f):
    """Choose equivalent branch predicates and coalesce the duration reload."""
    b = f.blocks
    for label, index in ((255, 3), (311, 3), (321, 5)):
        b[label][index].replace("<= 0", "< 1")
    for label in (260, 314):
        b[label][2].replace("<= 80", "< 81")
    b[496][1].replace(">= 32", "> 31")

    # Exchange the conditional and unconditional successors.
    before, after = b[440][-2:]
    before.replace("<", ">=").replace("_503", "_520")
    after.replace("_520", "_503")

    # With the reload already live, use the existing r2 copy on the
    # expiry edge instead of branching to a second reload.
    expire = b[537]
    expire[18].replace("_575", "_545")
    expire.insert(18, expire.pop(21))

    # The second member of the parallel pair still reads the old r0.
    contact = b[567]
    contact[0].registers({0: 3})
    for op in contact[2:4]:
        op.registers({0: 3, 3: 5})
    contact[4].registers({3: 0})
    for op in contact[5:8]:
        op.registers({3: 0, 5: 1})
    contact[8].registers({0: 3})


def feedback(f):
    """Use the PI32v2 indexed bit test and issue the left store in each arm."""
    b = f.blocks
    f.registers(171, 190, {12: 14, 15: 10, 13: 12, 14: 13, 10: 15})

    # A register bit test masks the index to five bits, so the explicit
    # C mask is redundant here. Do not touch the separate HELD shift.
    press = b[174]
    if press[6].text != "r5 = r5 & 0xFFFFFF1F":
        raise ValueError("Expected the PRESS index mask")
    press.pop(6)

    # Keep the sampled level in r2. Each arm writes left immediately and
    # shares the right store. Leave r2 unmodified for the two-motor case.
    select = b[182]
    test, both, _, middle, left, clear, end, done = select[5:]
    store_left, store_right = b[187]
    test.replace("!=", "==")
    clear.registers({5: 2})
    select[5:] = [test, left, store_left, clear, middle, both, copy(store_left), end, done]
    right, _ = b[186]
    b[186] = [right.registers({5: 2}), copy(store_left).registers({2: 8})]
    b[187] = [store_right.registers({5: 2})]


def schedule(f):
    rumble(f)
    buttons(f)
    nfc(f)
    motion(f)
    tracks(f)
    feedback(f)
