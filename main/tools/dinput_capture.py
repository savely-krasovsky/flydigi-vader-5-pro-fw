"""Capture the DInput reports (EF) of a controller and say how they arrive and
what the motion sensor shows in them.

    python dinput_capture.py                   ten seconds, then the summary
    python dinput_capture.py --seconds 30 --csv run.csv
                                               also keep every report
    python dinput_capture.py --read run.csv    the summary of a kept capture
    python dinput_capture.py --unclaimed       ask for the reports without
                                               claiming the outputs

Claims the outputs as SDL and Steam do, which makes Main send a report on
every pass, and gives them back at the end. Without a claim Main sends every
tenth. A claim needs "third-party control" on in the settings and nobody
else holding it, so close Steam and Flydigi's software first.

Talks to the controller on its cable, or to the receiver, through the HID
interface that carries the 32-byte frames (usage page 0xFFA0). Needs the
hidapi package: pip install hidapi.

The times are those at which this program got each report. USB hands
reports over once a millisecond, and the system may hold a few back and
deliver them together, so a single short or long interval says little.
The rate, the share of late reports and a pattern that repeats say more.
"""
import argparse
import csv
import math
import statistics
import struct
import sys
import time

VID, PID, USAGE_PAGE = 0x37D7, 0x2401, 0xFFA0
MAGIC = b"\x5a\xa5"
CMD_SET_DINPUT, CMD_SET_CONTROL, CMD_DINPUT = 0x11, 0x1C, 0xEF
FRAME_SIZE = 32
OWNER = b"capture"
# Main lets a claim lapse after a minute without a new one.
RENEW_SECONDS = 20
# The report from its command byte on: four stick axes, the buttons, two
# triggers, the gyroscope and the accelerometer, a byte that is not read
# and the flags.
REPORT = struct.Struct("<x4hI2B3h3hxB")
FIELDS = ("lx", "ly", "rx", "ry", "buttons", "lt", "rt", "gx", "gy", "gz", "ax", "ay", "az", "flags")
GYRO, ACCEL = ("gx", "gy", "gz"), ("ax", "ay", "az")
COLUMNS = ("us",) + FIELDS
# What SDL takes the full scale of a Vader 5 Pro to be: 2000 degrees a
# second, and 4096 counts to 1 g.
GYRO_DEGREES_PER_SECOND = 2000 / 32768
ACCEL_PER_G = 4096
# A report that comes later than this many typical intervals counts as late.
LATE = 2


def frame(command, payload):
    data = MAGIC + bytes([command, len(payload) + 2]) + payload
    data = data.ljust(FRAME_SIZE - 1, b"\0")
    return data + bytes([sum(data[2:]) & 0xFF])


def parse(report):
    """The fields of a DInput report by name, or None for anything else.
    hidapi puts a report ID before the frame on some systems. A frame of 32
    bytes carries a checksum, which has to hold; the receiver of the factory
    firmware 7.1.5.4 sends 31."""
    start = report.find(MAGIC, 0, 3)
    data = report[start:start + FRAME_SIZE]
    if start < 0 or len(data) < FRAME_SIZE - 1 or data[2] != CMD_DINPUT:
        return None
    if len(data) == FRAME_SIZE and sum(data[2:FRAME_SIZE - 1]) & 0xFF != data[FRAME_SIZE - 1]:
        return None
    return dict(zip(FIELDS, REPORT.unpack_from(data, 2)))


def claim_done(report):
    """Whether a report is Main's answer to a claim or a release, and if so
    whether it did as asked: None, False or True. An answer has a byte that
    says a payload follows, a byte that is not used, and then the payload,
    which starts with the outcome."""
    start = report.find(MAGIC, 0, 3)
    if start < 0 or len(report) < start + 6 or report[start + 2] != CMD_SET_CONTROL:
        return None
    return report[start + 3] == 1 and report[start + 5] == 1


def percentile(ordered, share):
    return ordered[min(len(ordered) - 1, int(len(ordered) * share))]


def interval_summary(times):
    """How the reports are spaced, from the microsecond each one came at."""
    gaps = sorted(later - earlier for earlier, later in zip(times, times[1:]))
    typical = statistics.median(gaps)
    return {
        "reports": len(times),
        "seconds": (times[-1] - times[0]) / 1e6,
        "rate": len(gaps) * 1e6 / (times[-1] - times[0]),
        "median": typical,
        "mean": statistics.fmean(gaps),
        "p99": percentile(gaps, 0.99),
        "worst": gaps[-1],
        "late": sum(gap > LATE * typical for gap in gaps),
    }


def longest_hold(rows, names):
    """The longest run of reports in which none of the named fields changed."""
    longest = run = 1
    for before, after in zip(rows, rows[1:]):
        run = run + 1 if all(before[name] == after[name] for name in names) else 1
        longest = max(longest, run)
    return longest


def spikes(values, limit):
    """Where one sample stands apart: it differs from the one before and the
    one after by more than limit, and those two are within limit of each
    other. This is the sample the firmware's filter is there to drop."""
    return [index for index in range(1, len(values) - 1)
            if abs(values[index] - values[index - 1]) > limit
            and abs(values[index] - values[index + 1]) > limit
            and abs(values[index + 1] - values[index - 1]) <= limit]


def axis_summary(rows, name, limit):
    values = [row[name] for row in rows]
    jumps = [abs(after - before) for before, after in zip(values, values[1:])]
    return {
        "low": min(values),
        "high": max(values),
        "mean": statistics.fmean(values),
        "deviation": statistics.pstdev(values),
        "jump": max(jumps),
        "spikes": spikes(values, limit),
    }


def turned(rows, name):
    """Degrees the controller turned about a gyroscope axis, by SDL's scale:
    each sample holds for the time until the next one."""
    counts = sum(before[name] * (after["us"] - before["us"]) for before, after in zip(rows, rows[1:]))
    return counts * GYRO_DEGREES_PER_SECOND / 1e6


def summary(rows, limit):
    """The lines of the report on a capture."""
    if len(rows) < 3:
        return [f"{len(rows)} reports are too few to say anything."]
    gaps = interval_summary([row["us"] for row in rows])
    lines = [
        f"{gaps['reports']} reports in {gaps['seconds']:.2f} s, {gaps['rate']:.1f} a second",
        f"interval, us: median {gaps['median']:.0f}, mean {gaps['mean']:.0f}, "
        f"99% under {gaps['p99']:.0f}, worst {gaps['worst']:.0f}",
        f"late, over {LATE} medians: {gaps['late']} ({100 * gaps['late'] / (gaps['reports'] - 1):.2f}%)",
        f"longest run without a change: gyroscope {longest_hold(rows, GYRO)} reports, "
        f"accelerometer {longest_hold(rows, ACCEL)}, whole report {longest_hold(rows, FIELDS)}",
        "",
        f"{'axis':5} {'low':>7} {'high':>7} {'mean':>9} {'deviation':>10} {'largest step':>13} {'spikes':>7}",
    ]
    found = {}
    for name in GYRO + ACCEL:
        axis = axis_summary(rows, name, limit)
        found[name] = axis["spikes"]
        lines.append(f"{name:5} {axis['low']:7} {axis['high']:7} {axis['mean']:9.1f} {axis['deviation']:10.1f} "
                     f"{axis['jump']:13} {len(axis['spikes']):7}")
    for name, indexes in found.items():
        if indexes:
            shown = ", ".join(f"{rows[index]['us'] / 1e6:.3f}" for index in indexes[:8])
            lines.append(f"{name} spikes at, s: {shown}{', ...' if len(indexes) > 8 else ''}")
    gravity = [statistics.fmean(row[name] for row in rows) / ACCEL_PER_G for name in ACCEL]
    lines += [
        "",
        "For the axes, by SDL's scales. Turn the controller a quarter about one axis and stop",
        "to see which of gx, gy and gz it is; hold it still to see where the accelerometer has down.",
        "turned, degrees: " + ", ".join(f"{name} {turned(rows, name):+.1f}" for name in GYRO),
        "mean acceleration, g: " + ", ".join(f"{name} {value:+.2f}" for name, value in zip(ACCEL, gravity))
        + f", length {math.hypot(*gravity):.2f}",
    ]
    return lines


def write_csv(path, rows):
    with open(path, "w", newline="", encoding="ascii") as out:
        writer = csv.DictWriter(out, COLUMNS)
        writer.writeheader()
        writer.writerows(rows)


def read_csv(path):
    with open(path, newline="", encoding="ascii") as source:
        return [{name: int(value) for name, value in row.items()} for row in csv.DictReader(source)]


def open_device():
    import hid  # Only a capture needs it; a kept one is read without.

    for info in hid.enumerate(VID, PID):
        if info["usage_page"] == USAGE_PAGE:
            device = hid.device()
            device.open_path(info["path"])
            return device
    sys.exit("No controller or receiver with the frame interface was found.")


def claim(device, take):
    """Takes or gives back the outputs. True if Main did as asked."""
    device.write(b"\0" + frame(CMD_SET_CONTROL, bytes([take]) + OWNER))
    deadline = time.monotonic() + 1.0
    while time.monotonic() < deadline:
        done = claim_done(bytes(device.read(64, 100)))
        if done is not None:
            return done
    return False


def capture(device, seconds, claimed):
    """The reports of the next seconds, each with the microsecond it came at,
    counted from the first."""
    rows, other = [], 0
    begin = renewed = time.monotonic()
    first = None
    while time.monotonic() - begin < seconds:
        report = bytes(device.read(64, 100))
        now = time.perf_counter_ns() // 1000
        if claimed and time.monotonic() - renewed > RENEW_SECONDS:
            device.write(b"\0" + frame(CMD_SET_CONTROL, b"\x01" + OWNER))
            renewed = time.monotonic()
        if not report:
            continue
        fields = parse(report)
        if fields is None:
            other += 1
            continue
        first = now if first is None else first
        rows.append({"us": now - first, **fields})
    return rows, other


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--seconds", type=float, default=10, help="how long to capture (default 10)")
    parser.add_argument("--csv", metavar="FILE", help="keep every report in this file")
    parser.add_argument("--read", metavar="FILE", help="summarize a kept capture instead of taking one")
    parser.add_argument("--unclaimed", action="store_true",
                        help="ask for the reports without a claim: every tenth pass")
    parser.add_argument("--spike", type=int, default=2000, metavar="COUNTS",
                        help="how far one sample stands from its neighbours to count as a spike (default 2000)")
    args = parser.parse_args()

    if args.read:
        rows = read_csv(args.read)
    else:
        device = open_device()
        claimed = not args.unclaimed and claim(device, True)
        if not claimed:
            if not args.unclaimed:
                print("The claim was refused: third-party control is off in the settings, or another "
                      "program holds it. Asking for the reports without it.")
            device.write(b"\0" + frame(CMD_SET_DINPUT, b"\0\x01"))
        try:
            rows, other = capture(device, args.seconds, claimed)
        finally:
            # Given back even when the claim seemed refused: its answer may
            # have been lost, and Main releases only what this name holds.
            if not args.unclaimed:
                claim(device, False)
            if not claimed:
                device.write(b"\0" + frame(CMD_SET_DINPUT, b"\0\0"))
            device.close()
        print(f"{'Claimed' if claimed else 'Unclaimed'}; {other} other reports were left out.")
        if args.csv:
            write_csv(args.csv, rows)
    print("\n".join(summary(rows, args.spike)))


if __name__ == "__main__":
    main()
