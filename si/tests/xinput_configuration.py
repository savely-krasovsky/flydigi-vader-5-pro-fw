"""Time SET_CONFIGURATION against the scheduled XInput feedback and report gates."""

import argparse

from board import CONTROLLER
from diff_input_loop import POWER_ONLY, controls
from machine import reference, require
from xinput_output import TimedUsb


class Configuration(TimedUsb):
    def stage_transfer(self):
        self.stage_setup(9, 1)  # SET_CONFIGURATION

    def sample(self, when):
        self.begin(10, configure=False)
        request, report = controls(0)
        centred = report[:6] + bytes(14)
        require(self.transaction(request) == POWER_ONLY, "Main reply before configuration")
        require(self.frame() == (), "Initial user delay")
        require(self.frame() == (), "Unconfigured XInput tick")

        reports = self.timed_frame(when)
        self.check_configuration()
        require(reports in ((), (centred,)), "Initial periodic XInput report")
        left, right = self.read(CONTROLLER + 39, "BB")  # Motor quiet counters
        require(left == right and left in (0, 1), "Idle motors during configuration")
        require(self.frame() == (centred,), "XInput on the next tick")
        require(self.read(CONTROLLER + 39, "BB") == (left + 1, right + 1),
                "Both idle counters advance on the next tick")
        return left, len(reports)


def compare(elf, app):
    differences = 0
    # The second active tick reads USB_HOST independently for feedback
    # and for the periodic EP1 report. An IRQ can land between the reads.
    for window in (range(1928, 1933), range(2244, 2250)):
        for when in window:
            factory = Configuration(app=app).sample(when)
            rebuilt = Configuration(elf=elf).sample(when)
            require(factory == (int(when <= 1929), int(when <= 2245)),
                    "Factory configuration boundary")
            if factory != rebuilt:
                print(f"IRQ after {when} steps, quiet count and reports "
                      f"factory {factory}, rebuilt {rebuilt}")
                differences += 1
    return differences


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf")
    parser.add_argument("reference")
    args = parser.parse_args()
    count = compare(args.elf, reference(args.reference))
    print(f"XInput configuration timing differences: {count} of 11")
    raise SystemExit(int(count != 0))
