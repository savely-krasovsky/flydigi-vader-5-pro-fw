"""Complete the SPI transfer on individual guest steps of a scheduled XInput tick."""

from boundary import TICK_STEPS, last_step
from machine import require
from test_diff_input_loop import TimedInputLoop, XINPUT_FEEDBACK, controls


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


def test_xinput_sampling(elf, app):
    # The first 32 stick updates use centred coordinates. A sample that arrives
    # during the tick replaces the inputs that the report has not read yet.
    previous, current = (controls(i)[1][:6] + bytes(14) for i in (0, 1))
    groups = {"A/B": slice(2, 4), "LT": slice(4, 5), "RT": slice(5, 6)}
    for image in ({"app": app}, {"elf": elf}):
        for name, group in groups.items():
            def updated(when):
                return TimedInput(**image).sample(when)[0][group] == current[group]

            last = last_step(updated, *TICK_STEPS)
            for when in range(last - 1, last + 3):
                report, following = TimedInput(**image).sample(when)
                require(updated(when) == (when <= last), f"{name} after {when} steps")
                for other, value in groups.items():
                    require(report[value] in (previous[value], current[value]),
                            f"Torn {other} after {when} steps: {report.hex()}")
                require(report[6:] == previous[6:], "Centred sticks")
                # A changed report precedes the periodic send on the next tick.
                expected = (current,) if report == current else (current, current)
                require(following == expected, "Complete sample on the next tick")
