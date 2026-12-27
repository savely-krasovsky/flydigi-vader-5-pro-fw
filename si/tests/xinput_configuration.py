"""Time SET_CONFIGURATION against the scheduled XInput feedback and report gates."""

import argparse

from board import CONTROLLER
from diff_input_loop import POWER_ONLY, TimedInputLoop, controls
from machine import reference, require


class Configuration(TimedInputLoop):
    def stage_transfer(self):
        self.stage_setup(9, 1)  # SET_CONFIGURATION

    def sample(self, when, first):
        self.begin(10, configure=False)
        request, report = controls(0)
        centred = report[:6] + bytes(14)
        require(self.transaction(request) == POWER_ONLY, "Main reply before configuration")
        require(self.frame() == (), "Initial user delay")
        if not first:
            require(self.frame() == (), "Unconfigured XInput tick")

        # The first active tick can send both a changed and a periodic
        # report. Acknowledge EP1 between them, without consuming EP0 SETUP.
        self.auto_ack = True
        reports, delay = self.usb_frame(when, self.stage_transfer)
        self.check_configuration()
        require(reports == (centred,) * len(reports), "Initial XInput reports")
        left, right = self.read(CONTROLLER + 39, "BB")  # Motor quiet counters
        require(left == right and left in (0, 1), "Idle motors during configuration")
        require(self.frame() == (centred,), "XInput on the next tick")
        require(self.read(CONTROLLER + 39, "BB") == (left + 1, right + 1),
                "Both idle counters advance on the next tick")
        return left, len(reports), delay


def compare(elf, app, *, check_known=False):
    # Report both differences in the practical suite and fail on any
    # new one. A direct run is strict, including these two first-tick
    # arrivals. The factory expectations below are always checked.
    known = {2272: (0, 1, 0), 2275: (0, 0, 0)} if check_known else {}
    differences = total = failures = 0
    # On the first tick xinput_update also tries to send the changed
    # report. The periodic report reads USB_HOST after that attempt.
    for first, quiet, periodic, windows in (
            (True, 1933, 2275, (range(1931, 1936), range(2267, 2278))),
            (False, 1929, 2245, (range(1928, 1933), range(2244, 2250)))):
        for window in windows:
            for when in window:
                factory = Configuration(app=app).sample(when, first)
                rebuilt = Configuration(elf=elf).sample(when, first)
                count = int(when <= periodic) + int(first and when <= 2269)
                delay = int(first and when == 2272)
                require(factory == (int(when <= quiet), count, delay),
                        f"Factory configuration boundary at {when}: {factory}")
                if factory != rebuilt:
                    print(f"IRQ after {when} steps, quiet count, reports and IRQ delay "
                          f"factory {factory}, rebuilt {rebuilt}")
                    differences += 1
                    if not first or known.get(when) != rebuilt:
                        failures += 1
                total += 1
    print(f"XInput configuration timing: {total-differences}/{total} agree, "
          f"{differences} differences, {failures} outside the selected baseline")
    return failures


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf")
    parser.add_argument("reference")
    parser.add_argument("--check-known", action="store_true",
                        help="report two known first-tick differences and fail on new ones")
    args = parser.parse_args()
    failures = compare(args.elf, reference(args.reference), check_known=args.check_known)
    raise SystemExit(int(failures != 0))
