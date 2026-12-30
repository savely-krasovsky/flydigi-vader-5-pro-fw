"""Compare the mounted SDFILE registry in virtual and physical memory."""

from addresses import at, field
from machine import require

IMAGE = at("sd_image")
MOUNTS = at("mounts")


def bind_mounts(pair):
    """Resolve Mount.fs only after checking both directions of the live list."""
    def links(address):
        value = pair.factory.read(address, "2I")
        expected = tuple(pair.rebuilt.at(MOUNTS) if link == MOUNTS else link for link in value)
        require(pair.rebuilt.read(address, "2I") == expected, "Mount list links")
        return value

    mounts = []
    current, tail = links(MOUNTS)
    previous = MOUNTS
    while current != MOUNTS:
        mount = current - field("Mount.link")
        following, prior = links(current)
        require(prior == previous and mount not in mounts, "Mount list order")
        mounts.append(mount)
        previous, current = current, following
    require(previous == tail, "Mount list tail")

    for mount in mounts:
        fs = mount + field("Mount.fs")
        physical = pair.factory.physical(fs)
        require(pair.rebuilt.physical(fs) == physical, "Mount backing page")
        target = pair.bind_pointer(fs, "sdfile_ops")
        pair.bind_pointer(physical, target)
        require(tuple(cpu.read(fs, "I")[0] for cpu in pair.both) == target,
                "SDFILE operations")
    return tuple(mounts)
