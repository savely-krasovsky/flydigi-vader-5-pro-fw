"""Time an XInput vibration request against the scheduled user task."""

from board import controller
from machine import require
from test_diff_input_loop import TimedInputLoop, XINPUT_FEEDBACK, controls

VIBRATION = bytes([0, 8, 0, 80, 150, 0, 0, 0])


class TimedUsb(TimedInputLoop):
    def timed_frame(self, when):
        reports, delay = self.usb_frame(when, self.stage_transfer)
        require(delay == 0, "Expected immediate USB interrupt")
        return reports


class HostOutput(TimedUsb):
    def stage_transfer(self):
        self.stage_output(VIBRATION)

    def sample(self, warmup, when):
        self.begin(10)
        self.write(controller("rumble.profile"), "B", 184)  # Default motor profile
        require(self.transaction(controls(0)[0]) == XINPUT_FEEDBACK, "Main exchange")
        require(self.frame() == (), "Initial user delay")
        for _ in range(warmup):
            self.frame()
        reports = self.timed_frame(when)
        require(self.load(controller("hid_mailbox"), 8) == VIBRATION, "First HID bank")
        pending, = self.read(controller("hid_ready_mask"), "B")
        require(pending in (0, 1), "Unexpected HID bank")
        self.check_motors(not pending)
        self.check_feedback()
        following = self.frame()
        require(self.read(controller("hid_ready_mask"), "B") == (0,), "Pending command consumed")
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
        require(self.load(controller("rumble.request"), 2) == requests, "Left and right requests")
        require(self.read(controller("motors"), "BB") == levels, "Motor kick levels")


def test_xinput_output(elf, app):
    # The first tick sends an extra USB packet before the button sample.
    # The next two ticks differ in the analogue change detector.
    for warmup, last in enumerate((6641, 6367, 6358)):
        for when in range(last - 2, last + 4):
            factory = HostOutput(app=app).sample(warmup, when)
            rebuilt = HostOutput(elf=elf).sample(warmup, when)
            require(factory[0] == int(when > last), "Factory HID queue boundary")
            require(factory[1:] == rebuilt[1:], "USB IN reports during vibration request")
            require(rebuilt[0] == factory[0], f"Pending HID bank of tick {warmup + 1} after "
                                              f"{when} steps: {rebuilt[0]} != {factory[0]}")
