"""Allocate the Classic RX slot, status and ACL fragments after BR23 LTO."""

from .lto_assembly import Op


CLANG_INPUT = "859136327f7956e44ec3c6e37fbce7994e31b02e90035aad370e7e9c8080f722"


def controls(f):
    """Keep the slot through the lock and refill, and low through the selector."""
    b = f.blocks
    saved = {10: 15, 15: 14, 14: 9, 9: 10}
    entry = b[0]
    for op in entry[18:]:
        op.registers(saved)
    f.registers(3, 113, saved)
    entry[21].registers({2: 12})
    entry[30].registers({12: 4})

    # Spill the full low control in parallel with masking its readiness bit.
    # The retry path consumes the masked value and bypasses this spill.
    low = entry.pop(37).registers({2: 4})
    clear, high, zero, retry, done = b[4]
    b[4] = [clear.registers({12: 4}).replace("  #", ""), zero, high, retry, done]
    b[36][0].registers({12: 4}).text += "  #"
    b[36].insert(1, low)

    # r12 stays live across a stalled bank. Save it only after sampling the
    # descriptor. Predicate the optional TX refill before extracting flags.
    sample = b[46]
    slot = sample.pop(0)
    sample[5].registers({12: 4})
    flags = sample.pop(8).registers({4: 12, 12: 4})
    reload, skip = sample[9:11]
    sample[9:11] = [slot, skip.replace("r0 == 0) goto .LBB_48", "r12 != 0) {")]
    sample.append(Op("}"))
    b[48][0].replace("sp+36", "sp+32")
    b[48][4].registers({4: 12})
    b[48].insert(0, flags)
    return reload.registers({0: 4})


def dispatch(f):
    """Restore the bank and slot on the appropriate rearm edges."""
    b = f.blocks
    low, high = b[89][:2]
    del b[89][:2]
    b[89][0].registers({4: 12})
    b[89][1].registers({12: 4})
    b[92][0].registers({4: 12})
    b[91].insert(-1, low.registers({0: 4}).replace("sp+32", "sp+36"))
    b[96].insert(-1, high.registers({1: 4}).replace("sp+40", "sp+36"))

    # The LLID and length stay in r2 and r12 until ACL dispatch. Restore the
    # low control first, while the short zero-length path still has r4 free.
    b[97][0].registers({12: 4}).replace("sp+32", "sp+36")
    for op in b[97][3:7]:
        op.registers({3: 12, 12: 2})
    b[105][0].registers({0: 12}).replace("sp+36", "sp+32")
    b[105][1].registers({0: 12})
    # The snapshot is already a zero-extended byte.
    b[108][-1].replace("(r12 & 0xFF)", "r4")

    # Share the earlier enable call when both saved registers need reloading.
    # The short frame path still needs just the slot before the clock check.
    b[91].insert(1, Op(".LBB_103:"))
    b[91].insert(3, Op(".LBB_104:"))
    b[102].extend(b.pop(103))
    b[102].extend(b.pop(104))
    b[105].insert(1, Op(".LBB_supervise:"))
    for label in (91, 29, 31, 32, 33):
        for op in b[label]:
            if ".LBB_105" in op.text:
                op.replace(".LBB_105", ".LBB_supervise")


def length(move, source):
    """Fold the unsigned halfword conversion into a copy of the ACL length."""
    return move.replace("= " + source, "= uextra(r12, p:0, l:16)")


def payload(f, low):
    """Keep the LLID live across control dispatch and partial packet release."""
    b = f.blocks
    f.registers(5, 12, {2: 3, 3: 2})
    data = b[12].pop(0).registers({12: 1}).replace("sp+32", "sp+12")
    start, size, common, alloc = b[13], b[18], b[20], b[21]
    grow = b[35]

    # Both ACL_START arms need the sampled data and frame. Save the bank
    # before consulting discard_acl, and spill the LLID only on replacement.
    for op in start[:6]:
        op.registers({4: 1, 2: 3, 12: 2})
    b[13] = [
        *start[:6], grow[1].registers({2: 3}), start[6], start[11].registers({4: 1}),
        *start[7:11], start[18].replace("sp+16", "sp+36"), start[14].registers({3: 2}),
        start[12], start[15], *start[19:],
    ]
    size[0].registers({2: 1})
    size[1].registers({2: 1})
    size[4].replace("<= 2047", "< 2048")
    size.insert(5, size.pop(14).replace("sp+32", "sp+16"))
    for op in size[6:]:
        op.registers({4: 12})
    size.insert(0, data)

    # On the direct allocation path r4 holds the LLID across receive_alloc.
    # Once reloaded, the low control frees its spill for the completion flag.
    b[20] = [alloc[1].registers({2: 3}), common[0], alloc[3].registers({4: 1}), common[1]]
    b[21] = [
        length(alloc[0], "r3").replace("  #", ""), start[13].replace("  #", ""),
        alloc[4], start[16].registers({2: 1}), low, alloc[5].registers({1: 2}),
    ]
    copy = b[22]
    amount = length(copy.pop(1), "r4")
    copy[1].replace("[sp]", "[sp+36]").registers({1: 2})
    copy[2].registers({4: 12})
    copy[3].registers({12: 1})
    copy.insert(6, amount)

    # Capacity is needed only until the completion test. Load it in
    # parallel with the length conversion and join at the common copy.
    b[35] = [
        grow[2], grow[3].replace("[sp+4]", "[sp]"), grow[4],
        length(grow[7].registers({3: 1}), "r2"),
        grow[8].registers({2: 3}).replace("[sp+4]", "[sp]"), grow[6].registers({1: 2}),
        grow[9].registers({3: 1, 2: 3}), grow[10], grow[11].registers({1: 2}), grow[12],
        start[17].registers({3: 1}), grow[13],
    ]


def fragments(f):
    """Reuse the packet spill on both the release and append paths."""
    b = f.blocks
    part = b[25]
    part[0].registers({1: 2})
    part[2].registers({1: 2}).replace("_28", "_104")
    part[3].registers({2: 3})
    part[6].registers({4: 1})
    part[7].registers({1: 2})
    part[8].registers({4: 2})
    part[9].registers({4: 2, 2: 3})
    count = length(part[5].registers({4: 2}), "r1")
    b[25] = [
        part[0], *part[2:5], *part[6:10], count, part[11].registers({3: 2}),
        part[10].replace("r3 += r0  #", "r4 = r0 + r2"),
        part[12].registers({2: 3}), part[13].registers({2: 3}), part[14].registers({3: 4}),
        part[15].replace("r4", "[sp+4]"), *part[16:19], part[20], part[19].registers({4: 1}),
    ]
    packet = b[28].pop(0)
    f.registers(30, 31, {4: 12})

    # Both queue paths supply the completed packet in r1. Address the queue
    # relative to the existing index pointer (link + 8), keeping r15 as owner.
    done, notify = b[31], b[32]
    done.insert(5, notify[1])
    done[6].replace("[sp]", "[sp+36]")
    b[32] = [
        notify[2].replace("r12 + 232", "r6 + 224"), *notify[3:6],
        notify[6].registers({12: 15}), *notify[8:],
    ]

    # The copy count already occupies r2. Keep r12 for the post-copy length
    # increment, then restore both saved controls before checking completion.
    join = b[33]
    b[33] = [
        join[4].registers({2: 4}), *join[:4], *join[5:9], packet,
        join[9].registers({4: 1}), join[11].registers({1: 12}).replace("  #", ""),
        join[13].registers({1: 2}), join[14].registers({4: 1}),
        part[1], notify[7].registers({12: 4}).replace("sp+32", "sp+36"),
        join[15], join[16].registers({1: 2}), *join[17:],
    ]


def schedule(f):
    low = controls(f)
    dispatch(f)
    payload(f, low)
    fragments(f)
