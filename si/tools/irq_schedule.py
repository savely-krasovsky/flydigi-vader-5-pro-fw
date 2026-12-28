"""Schedule the inlined BR23 Classic RX interrupt from its C implementation."""

from .lto_assembly import Op

# Hash of Clang's unassembled function with local label numbers normalized.
CLANG_INPUT = "50043feb735b19f70fdad5b1e57a1fd42fae26d391ca4c741d897d697c75ccfc"


def dut(f):
    """Keep the sampled controls in saved registers across both refresh paths."""
    b = f.blocks
    f.registers(15, 16, {15: 9, 8: 13})
    f.registers(17, 23, {15: 9, 10: 11, 9: 10, 11: 12})
    f.registers(23, 25, {15: 9, 8: 13, 4: 12, 2: 14})

    # Loopback shares the length, LLID and bank with the control packet.
    # Issue the source address calculation in parallel with the length store.
    f.registers(25, 27, {9: 8, 10: 4, 4: 10, 8: 13, 12: 15})
    f.registers(27, 34, {15: 9, 9: 8})
    b[25][5], b[25][6] = b[25][6], b[25][5]
    f.registers(34, 39, {12: 15, 4: 12, 2: 14})
    enable = b[39]
    high = enable.pop(1).registers({2: 14})
    low = b[43].pop(0).registers({4: 12})
    enable.insert(3, enable.pop(0).replace("  #", ""))
    f.registers(39, 46, {12: 15, 7: 4, 9: 7, 15: 9})

    # After decoding the status, reuse r4 for length and r7 for zero.
    control = b[46]
    control[0].registers({7: 4})
    for op in control[3:8]:
        op.registers({10: 4, 9: 7, 4: 10})
    control[7].replace("r7 =", "r8 =")
    control[5].replace("_58", "_57")
    control.insert(7, control.pop(4))
    control[8].registers({4: 10})
    for op in control[15:]:
        op.registers({9: 8, 10: 4, 8: 13, 12: 15})
    length = control.pop(-2)
    length.text += "  #"
    control.insert(20, length)
    f.registers(53, 56, {15: 9, 12: 15})

    # Put the ordinary refresh first. Both arms now spill immediately
    # before rearming. Only the accepted-control path skips clearing r7.
    b[58].append(b[56].pop())
    order = list(b)
    order.remove(56)
    order.insert(order.index(59), 56)
    f.blocks = {key: b[key] for key in order}
    f.registers(59, 68, {15: 9, 9: 8, 10: 14, 12: 15})
    b[59][:0] = [high, low]
    for op in b[68][:3]:
        op.registers({9: 8, 12: 15})
    b[68][3].registers({13: 15})
    f.registers(70, 108, {15: 9, 9: 8, 10: 14, 13: 15, 14: 10, 8: 13})


def advance(f):
    """Clear the processed bank before selecting the pending byte."""
    b = f.blocks
    end, low, copy, high, bank, choose, other = b[108]
    zero, pending, clear, keep = b[111]
    publish, repeat, done = b[113]
    # r2 and r3 retain the two stack reloads. r1:r0 hold the cleared pair.
    b[108] = [
        end.registers({13: 15}), zero.registers({1: 0}),
        low.registers({4: 2}), copy.registers({4: 2, 0: 1}),
        high.registers({2: 3}), bank.registers({3: 4}), choose.registers({3: 4}),
        clear.registers({4: 1}), other.registers({2: 3}),
    ]
    b[111] = [pending.registers({3: 4}), keep.registers({1: 2, 2: 3})]
    b[113] = [
        Op("r14 = r0", publish.location), publish.registers({2: 12}),
        repeat.registers({0: 2}), done,
    ]


def role(f):
    """Factor the low-bank test and predicate the high-bank selection."""
    b = f.blocks
    f.registers(114, 128, {11: 13, 14: 15, 9: 10, 13: 14})
    b[114][-1].registers({6: 0})
    b[116][0].registers({7: 15})
    retry = b[116].pop()
    preferred, empty, choose_high, accept = b[117]
    choose_low, ready = b[120]
    # The 0xff fallback lives in r0 until a ready bank is selected.
    b[117] = [preferred, choose_low.replace("= 1", "= 0"), empty, accept.replace("_121", "_122")]
    b[120] = [ready.replace("!=", "==").replace("_122", "_121"), choose_high.replace("= 1", "= 0")]
    b[121][0].registers({15: 7})
    b[121][1].replace("= 0", "= 1")

    # Discard the high bank on the fall-through. The low readiness bit
    # remains live across radio_enable_rx. Recompute it after clearing low.
    rearm = b[125]
    rearm[3].replace("!=", "==")
    clear_high, test_low, exit_high = b[127]
    test_low.replace("(r15 & 0xFF)", "r15").replace("_116", "_117")
    marker, clear_low, test_high, exit_low = rearm[4:]
    test_high.replace("_117", "_116")
    rearm[4:] = [clear_high, retry, test_low, exit_high]
    b[127] = [clear_low, marker, test_high, exit_low]
    f.registers(129, 133, {11: 12, 15: 9, 9: 10})
    f.registers(133, 151, {11: 13, 15: 9, 9: 10, 10: 11})


def discovery(f):
    """Share the page response base and reuse the live clock pointer."""
    b = f.blocks
    for n in (159, 187):
        for op in b[n]:
            op.registers({7: 1})
    for n in (164, 206):
        block = b[n]
        i, = (i for i, op in enumerate(block) if op.text == "r0 = [sp+28]")
        block.pop(i)
        block[i].replace("[r0+0]", "[r6+420]")
    # The frame is needed only once the scan substate has been incremented.
    frame, = b[191]
    b[191] = []
    scan = b[193]
    base = scan.pop(5).registers({7: 3}).replace("  #", "")
    for op in scan:
        op.registers({6: 7, 7: 6})
    scan[7:7] = [frame.registers({7: 3}), base]
    # On the zero-limit edge the original rechecks the request for null.
    # The nonzero counter path goes straight to the deadline comparison.
    b[218][14].replace("_223", "_limit")
    b[222].insert(-1, Op(".LBB_limit:"))
    b[267][8].registers({11: 5})


def schedule(f):
    dut(f)
    advance(f)
    role(f)
    discovery(f)
