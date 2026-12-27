"""Time an XInput vibration request against the scheduled user task."""

import argparse

from board import CONTROLLER
from diff_input_loop import InputLoop, USB_IRQ, XINPUT_FEEDBACK, controls
from machine import reference, require

VIBRATION = bytes([0, 8, 0, 80, 150, 0, 0, 0])


class TimedUsb(InputLoop):
    deadline = None

    def run(self, count):
        if self.deadline is not None:
            left = self.deadline - self.cpu.steps
            require(left >= 0, "Missed USB interrupt")
            if left:
                count = min(count, left)
            else:
                self.deadline = None
                self.stage_transfer()
                self.signal(USB_IRQ)
        return super().run(count)

    def timed_frame(self, when):
        self.deadline = self.cpu.steps + when
        reports = self.frame()
        require(self.deadline is None, "Expected USB interrupt during input")
        return reports


class HostOutput(TimedUsb):
    def stage_transfer(self):
        self.stage_output(VIBRATION)

    def sample(self, warmup, when):
        self.begin(10)
        self.write(CONTROLLER + 34, "B", 184)  # Default motor profile
        require(self.transaction(controls(0)[0]) == XINPUT_FEEDBACK, "Main exchange")
        require(self.frame() == (), "Initial user delay")
        for _ in range(warmup):
            self.frame()
        reports = self.timed_frame(when)
        require(self.load(CONTROLLER + 2732, 8) == VIBRATION, "First HID bank")
        pending, = self.read(CONTROLLER, "B")
        require(pending in (0, 1), "Unexpected HID bank")
        self.check_motors(not pending)
        self.check_feedback()
        following = self.frame()
        require(self.read(CONTROLLER, "B") == (0,), "Pending command consumed")
        self.check_motors(True)
        self.check_feedback()
        return pending, reports, following

    def check_feedback(self):
        # XInput updates the SI motor cache. Only Switch publishes those
        # levels from exchange_receive on receipt of a new Main sample.
        require(self.transaction() == XINPUT_FEEDBACK, "XInput SPI poll")
        require(self.transaction(controls(0)[0]) == XINPUT_FEEDBACK, "XInput exchange")

    def check_motors(self, active):
        requests = VIBRATION[3:5] if active else bytes(2)
        levels = (204, 204) if active else (0, 0)
        require(self.load(CONTROLLER + 32, 2) == requests, "Left and right requests")
        require(self.read(CONTROLLER + 58, "BB") == levels, "Motor kick levels")


def compare(elf, app):
    differences = 0
    # The first tick sends an extra USB packet before the button sample.
    # The next two ticks differ in the analogue change detector.
    for warmup, last in enumerate((6641, 6367, 6358)):
        for when in range(last - 2, last + 4):
            factory = HostOutput(app=app).sample(warmup, when)
            rebuilt = HostOutput(elf=elf).sample(warmup, when)
            require(factory[0] == int(when > last), "Factory HID queue boundary")
            require(factory[1:] == rebuilt[1:], "USB IN reports during vibration request")
            if factory[0] != rebuilt[0]:
                print(f"Tick {warmup + 1} after {when} steps, pending HID bank "
                      f"factory {factory[0]}, rebuilt {rebuilt[0]}")
                differences += 1
    return differences


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf")
    parser.add_argument("reference")
    args = parser.parse_args()
    count = compare(args.elf, reference(args.reference))
    print(f"XInput vibration timing differences: {count} of 18")
    raise SystemExit(int(count != 0))
