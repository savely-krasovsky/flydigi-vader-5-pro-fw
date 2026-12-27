"""Compare SPI completion on individual guest steps of a scheduled XInput tick."""

import argparse

from diff_input_loop import TimedInputLoop, XINPUT_FEEDBACK, controls
from machine import reference, require


class TimedInput(TimedInputLoop):
    def sample(self, steps):
        self.begin(10)
        require(self.transaction(controls(0)[0]) == XINPUT_FEEDBACK, "Initial Main sample")
        require(self.frame() == (), "Initial user delay")
        request, _ = controls(1)
        reports, reply = self.spi_frame(request, steps)
        require(reply == XINPUT_FEEDBACK, "Main reply")
        require(len(reports) == 3 and reports[0] == bytes([0, 20, 1]) + bytes(17)
                and reports[1] == reports[2], "Initial XInput transfers")
        return reports[1], self.frame()


def compare(elf, app):
    # The first 32 stick updates use centred coordinates. The three
    # boundaries below fall just before reading A/B, LT and RT.
    previous, current = (controls(i)[1][:6] + bytes(14) for i in (0, 1))
    differences = 0
    for name, edge, start, end in (("A/B", 6226, 2, 4), ("LT", 6284, 4, 5), ("RT", 6290, 5, 6)):
        for offset in (-1, 0, 1):
            when = edge + offset
            factory = TimedInput(app=app).sample(when)
            rebuilt = TimedInput(elf=elf).sample(when)
            split = end if offset > 0 else start
            require(factory[0] == previous[:split] + current[split:], f"Factory {name} boundary")
            for report, following in (factory, rebuilt):
                # A changed report precedes the periodic send on the next tick.
                expected = (current,) if report == current else (current, current)
                require(following == expected, "Complete sample on the next tick")
            if factory != rebuilt:
                print(f"{name} after {when} steps: factory {factory[0].hex()} "
                      f"rebuilt {rebuilt[0].hex()}")
                differences += 1
    return differences


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf")
    parser.add_argument("reference")
    args = parser.parse_args()
    count = compare(args.elf, reference(args.reference))
    print(f"XInput ticks with different reports: {count} of 9")
    raise SystemExit(int(count != 0))
