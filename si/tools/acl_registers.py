"""Assign the reconstructed host registers in BR23 LTO block order.

Run on the unmodified Function before adjusting its control-flow layout.
Pass whole Clang blocks for a value that stays live across their operations.
Use slices only where a physical register is reused inside the same block.
Assignments apply simultaneously, preserving all sources of a register swap.
"""

CLANG_INPUT = "60ecd210d64e7b92bf0fefe69da8eee5074ca31ffc7ba7a3bea969747650757c"


def _saved(b, pin):
    # Controller state, startup data, UUID bytes and the high CID octet
    # survive the calls made while assembling the packet. Keep the ABI
    # save and restore lists intact. The SMP and HID paths reuse r8.
    pin({15: 6, 8: 10, 10: 12, 12: 5}, b[0][18:], *(k for k in b if 0 < k < 759))
    pin({8: 8}, 18, 131, 133)

    # The common ATT reply templates carry the handle and CID together.
    bearers = (194, 206, 303, 317, 377, 409, 413, 457, 524, 536, 540,
               548, 562, 569, 612, 635, 642, 656, 666, 737, 752)
    pin({7: 8}, *bearers)
    # The descriptor-range checks only need the end handle until the
    # first shared reply stub. Its low register is free after each test.
    pin({5: 1}, 298, 352, 388, 423, 438, 508, *(k for k in b if 600 <= k < 749))

    # Leave the address operands intact where the scheduling pass folds
    # the base and displacement into a single load or store.
    pin({15: 15}, b[259][13:], 289, 304, 308, b[505][6:], b[511][11:], 528, 599)


def _dispatch(b, pin):
    # First snapshot the CID and request arguments, then reuse the same
    # registers for the classic opcode and the local channel allocation.
    pin({0: 2, 2: 3}, b[0][28:40])
    pin({0: 1, 1: 2}, b[0][40:])
    pin({1: 2}, b[4][:2])
    pin({5: 2, 1: 2, 2: 0, 0: 1}, b[4][3:15])
    pin({1: 0}, b[4][15:17])
    pin({0: 1}, b[4][20:])
    pin({0: 1, 1: 0}, 9)
    # The LE request keeps the connection and type across the CID test.
    pin({6: 2, 5: 7, 1: 15, 2: 1, 7: 0}, b[10][:24])
    pin({6: 3}, b[10][25:])
    pin({3: 2, 6: 3}, 33, 44)
    pin({1: 8}, b[37][3:4])
    pin({1: 0}, 46)
    pin({3: 2}, 138)


def _classic(b, pin):
    # The SDP search replies all copy into the same signal buffer.
    search = b[25]
    pin({0: 2, 2: 8, 6: 5}, search[:9])
    pin({0: 1}, search[9:11])
    pin({0: 2}, search[11:14], search[18:20])
    pin({0: 1, 1: 2}, search[20:26])
    pin({4: 3, 0: 2, 3: 0}, search[34:40], b[263][10:16], b[267][10:16])
    pin({0: 1}, b[263][:2], b[267][:2])
    pin({0: 2}, 39, 264, 268)
    pin({2: 8}, 265, 270)
    pin({0: 1, 1: 2}, 94, 271, 285, 294)
    pin({0: 1, 1: 2, 2: 3}, 98, 295)
    pin({3: 0, 0: 1}, b[99][:2])
    pin({0: 2}, b[101][:2])
    pin({0: 3}, b[101][3:4], b[101][6:7])
    pin({5: 2}, b[101][9:13])
    pin({0: 1}, b[101][14:], b[104][:5])
    pin({1: 2}, 104)
    pin({0: 1, 1: 2, 4: 3, 5: 4}, 272, 286)
    pin({2: 8, 1: 2, 0: 1, 3: 0}, b[273][:8], b[287][:8])

    # HID control and interrupt handling.
    pin({0: 2, 1: 0}, b[41][:2], b[47][:2])
    pin({2: 3}, b[47][13:14])
    pin({4: 5, 5: 8}, b[79][:10])
    pin({7: 4, 5: 7, 4: 5}, b[79][11:25])
    pin({0: 2}, b[131][:2])
    pin({4: 10}, b[131][7:])
    pin({0: 2, 1: 4, 6: 1}, 132)
    pin({2: 3, 3: 0, 4: 10}, 133)
    pin({1: 0}, b[157][6:8])


def _signaling(b, pin):
    pin({0: 1}, b[118][:2])
    pin({0: 2, 2: 3}, b[118][2:], 120, 121)
    pin({3: 0, 0: 2}, b[122][:2])
    pin({1: 2}, b[122][14:], 290, b[291][:1])
    pin({4: 2, 3: 4}, b[222][8:], 355)
    pin({2: 3, 3: 4, 4: 2}, 357)

    # Allocate the incoming CID, then pass the two remote octets through
    # the service switch and into the shared response.
    pin({0: 1, 1: 2, 2: 3}, 254)
    pin({0: 1, 1: 0}, b[255][:8])
    pin({1: 2}, b[255][8:], b[259][:8])
    pin({5: 0}, 256)
    pin({1: 2, 2: 3}, 257)
    pin({1: 2, 2: 3, 3: 4, 4: 5}, 258)
    pin({2: 4, 1: 0}, b[259][9:12])
    pin({3: 5, 2: 4}, b[259][12:])
    pin({1: 3}, 262, 305)
    pin({2: 3, 1: 3}, b[306][:1])
    pin({1: 2, 2: 3}, b[306][2:])
    pin({1: 2, 0: 1}, b[307][:3])
    pin({0: 1}, b[296][:1])
    pin({1: 0}, b[308][11:12])


def _attributes(b, pin):
    # Assemble the UUID after testing the active profile.
    pin({0: 15}, b[188][4:5])
    pin({1: 15, 2: 1, 0: 15, 14: 1}, b[196][1:11])
    pin({1: 15, 2: 1}, b[210][5:8])
    pin({1: 15}, b[311][1:2])

    # Keep the length of the variable-size reply in r8 across the copy.
    pin({1: 3, 5: 0, 3: 2, 2: 1}, b[511][13:20])
    pin({1: 8}, b[511][22:27])
    pin({0: 5}, b[511][28:30])
    pin({7: 1, 6: 7}, b[512][:3])
    pin({5: 1, 6: 7, 7: 5}, b[512][3:])
    pin({5: 4, 4: 3, 3: 2, 2: 6}, b[528][3:9])
    pin({2: 5}, b[528][9:])


def _writes(b, pin):
    # Command and request copies share the controller base but use
    # different index and source registers.
    pin({0: 4, 4: 6, 15: 2}, b[140][:2])
    pin({3: 2, 2: 3}, b[140][2:])
    pin({1: 4, 4: 6, 15: 3}, b[319][:2])
    pin({5: 3, 3: 5}, b[319][2:])

    # Short identity reply and the profile checksum loop.
    command = b[141]
    pin({4: 8}, command[:13])
    pin({5: 4, 4: 8}, command[15:19])
    pin({5: 4}, command[21:22])
    pin({1: 2, 4: 0, 0: 1}, command[31:33])
    pin({2: 3, 0: 2}, command[34:36])
    pin({0: 1, 1: 2, 2: 0, 3: 2}, 231)
    pin({0: 1, 2: 0}, b[232][:2])
    pin({0: 4, 4: 0}, 242, b[243][:2])
    pin({5: 3}, b[330][1:2], *(b[k][1:] for k in (335, 337, 339, 341)))
    pin({5: 3, 6: 5}, 343)
    pin({2: 0, 3: 2}, 344)
    pin({0: 2}, b[625][:2])
    pin({1: 0, 0: 1}, b[625][2:8])

    # The serial transfer retains its update buffer in r8.
    pin({4: 8}, b[320][21:], 477, 620)
    pin({4: 8, 6: 7}, 328)
    pin({0: 1, 1: 0}, 347, 587)
    pin({1: 0}, 349, b[590][:3])
    pin({7: 4, 6: 7}, b[478][:2])
    pin({6: 4}, b[478][2:])
    pin({6: 5}, b[479][:16])
    pin({5: 0}, 585)
    pin({1: 0, 6: 7}, 588)
    pin({0: 1}, b[590][3:])


def registers(function):
    if function.fingerprint() != CLANG_INPUT:
        raise ValueError("Unexpected host_acl instruction layout")
    b = function.blocks
    plan = {}

    def pin(mapping, *spans):
        for span in spans:
            for op in b[span] if isinstance(span, int) else span:
                plan.setdefault(op, {}).update(mapping)

    for group in (_saved, _dispatch, _classic, _signaling, _attributes, _writes):
        group(b, pin)
    for op, mapping in plan.items():
        op.registers(mapping)

    # Clang reused the last input register as the destination in these loads and casts.
    b[10][23].replace("r2 = ", "r3 = ")
    b[25][19].replace("r2 = ", "r1 = ")
    b[131][6].replace("r4 = ", "r10 = ")
    b[528][5].replace("r6 = ", "r5 = ")
