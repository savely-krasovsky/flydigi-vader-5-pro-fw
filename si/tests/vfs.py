"""Compare the mounted SDFILE registry in virtual and physical memory."""

from machine import require

MOUNTS = 0x2944


def bind_mounts(pair):
    """Resolve Mount.fs only after checking both directions of the live list."""
    def links(address):
        value = pair.factory.read(address, "2I")
        require(pair.rebuilt.read(address, "2I") == value, "Mount list links")
        return value

    mounts = []
    current, tail = links(MOUNTS)
    previous = MOUNTS
    while current != MOUNTS:
        mount = current - 64  # Mount.link
        following, prior = links(current)
        require(prior == previous and mount not in mounts, "Mount list order")
        mounts.append(mount)
        previous, current = current, following
    require(previous == tail, "Mount list tail")

    for mount in mounts:
        field = mount + 8
        physical = pair.factory.physical(field)
        require(pair.rebuilt.physical(field) == physical, "Mount backing page")
        target = pair.bind_pointer(field, 0x1E2CAB8, "sdfile_ops")
        pair.bind_pointer(physical, *target)
        require(tuple(cpu.read(field, "I")[0] for cpu in pair.both) == target, "SDFILE operations")
    return tuple(mounts)
