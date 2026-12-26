"""Working RAM for tasks, queues and their wired-in scheduler globals."""

LIST = 0x18200
ITEMS = LIST + 20
QUEUE = 0x18400
STORAGE = 0x18500
LOCK_DEPTH = 0x11964


def members(machine, address):
    """Check both directions and membership before yielding the owners."""
    count, cursor, key, first, last = machine.read(address, "5I")
    end = address + 8
    if count > 64 or key != 0xFFFFFFFF:
        raise AssertionError("Invalid list header")
    links = [end]
    current = first
    for _ in range(count):
        _, following, previous, task, container = machine.read(current, "5I")
        if current in links or previous != links[-1] or container != address:
            raise AssertionError("Broken task links")
        yield task
        links.append(current)
        current = following
    if current != end or last != links[-1] or cursor not in links:
        raise AssertionError("List did not end at sentinel")
