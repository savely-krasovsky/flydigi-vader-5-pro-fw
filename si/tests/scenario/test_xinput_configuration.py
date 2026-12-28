"""Time SET_CONFIGURATION against the scheduled XInput feedback and report gates."""

from board import controller
from boundary import last_step
from machine import require
from test_diff_input_loop import POWER_ONLY, TimedInputLoop, controls


# The range of steps in which the tick looks at the USB configuration.
CONFIGURATION_STEPS = 1700, 3000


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
        reports, _ = self.usb_frame(when, self.stage_transfer)
        self.check_configuration()
        require(reports == (centred,) * len(reports), "Initial XInput reports")
        left, right = self.read(controller("rumble.quiet"), "BB")  # Motor quiet counters
        require(left == right and left in (0, 1), "Idle motors during configuration")
        require(self.frame() == (centred,), "XInput on the next tick")
        require(self.read(controller("rumble.quiet"), "BB") == (left + 1, right + 1),
                "Both idle counters advance on the next tick")
        return left, len(reports)


def test_xinput_configuration(elf, app):
    # On the first tick xinput_update also tries to send the changed
    # report. The periodic report reads USB_HOST after that attempt.
    for first in (True, False):
        for image in ({"app": app}, {"elf": elf}):
            def sample(when):
                return Configuration(**image).sample(when, first)

            # Neither the motors nor a report can see a later configuration.
            quiet = last_step(lambda when: sample(when)[0] == 1, *CONFIGURATION_STEPS)
            edges = [quiet]
            for reports in range(1 + first, 0, -1):
                edges.append(last_step(lambda when: sample(when)[1] >= reports,
                                       *CONFIGURATION_STEPS))
            require(edges == sorted(set(edges)), f"Configuration order {edges}")
            for edge in edges:
                for when in range(edge - 1, edge + 3):
                    expected = (int(when <= quiet), sum(when <= last for last in edges[1:]))
                    require(sample(when) == expected, f"USB configuration after {when} steps")
