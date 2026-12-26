#!/usr/bin/env python3
"""Drives the four motors of a controller with the vibration command.

    python vibrate.py 0 0 255 0              # the left trigger motor, 3 s
    python vibrate.py 80 80 0 0 --seconds 10 # both grips

The levels are for the left grip, the right grip, the left trigger and the
right trigger, 0 to 255. The command is repeated every second, as a host
repeats a level that goes on, and the motors are stopped at the end. Needs
`pip install hidapi`, over the cable or the receiver.
"""

import argparse
import time

from dinput_capture import frame, open_device

CMD_VIBRATION = 0x12
REPEAT_SECONDS = 1


def command(levels):
    """The vibration command for four levels, as it is written to the device."""
    return b"\0" + frame(CMD_VIBRATION, bytes(levels))


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("levels", type=int, nargs=4, metavar="LEVEL",
                        help="left grip, right grip, left trigger, right trigger: 0 to 255")
    parser.add_argument("--seconds", type=float, default=3, help="how long to drive them")
    args = parser.parse_args()
    if not all(0 <= level <= 255 for level in args.levels):
        parser.error("a level is 0 to 255")

    device = open_device()
    try:
        end = time.monotonic() + args.seconds
        while time.monotonic() < end:
            device.write(command(args.levels))
            time.sleep(min(REPEAT_SECONDS, max(end - time.monotonic(), 0)))
    finally:
        device.write(command((0, 0, 0, 0)))
        device.close()


if __name__ == "__main__":
    main()
