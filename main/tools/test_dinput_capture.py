"""Run dinput_capture.py over made-up reports and captures."""
import importlib.util
import struct
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("dinput_capture", HERE / "dinput_capture.py")
dinput_capture = importlib.util.module_from_spec(spec)
spec.loader.exec_module(dinput_capture)


def report(gyro=(0, 0, 0), accel=(0, 0, 4096), sticks=(1, -2, 3, -4), buttons=0x04030201, triggers=(5, 6), flags=1):
    """A DInput frame as Main sends it, laid out by the offsets of docs/protocol.md."""
    data = bytearray(32)
    data[0:3] = b"\x5a\xa5\xef"
    struct.pack_into("<4h", data, 3, *sticks)
    struct.pack_into("<I", data, 11, buttons)
    data[15:17] = bytes(triggers)
    struct.pack_into("<3h", data, 17, *gyro)
    struct.pack_into("<3h", data, 23, *accel)
    data[30] = flags
    data[31] = sum(data[2:31]) & 0xFF
    return bytes(data)


def check_parse():
    fields = dinput_capture.parse(report(gyro=(-7, 8, -9), accel=(10, -11, 12)))
    assert fields == dict(lx=1, ly=-2, rx=3, ry=-4, buttons=0x04030201, lt=5, rt=6,
                          gx=-7, gy=8, gz=-9, ax=10, ay=-11, az=12, flags=1)
    # With a report ID before it, and as the older receiver sends it, without a checksum.
    assert dinput_capture.parse(b"\x03" + report()) == dinput_capture.parse(report())
    assert dinput_capture.parse(report()[:31]) == dinput_capture.parse(report())
    broken = bytearray(report())
    broken[20] ^= 1
    for other in (bytes(broken), report()[:30], b"", b"\x5a\xa5\x35" + bytes(29),
                  b"\0\0" + report(), dinput_capture.frame(0x1C, b"\x01")):
        assert dinput_capture.parse(other) is None, other
    # Main's answer to a claim: the command, 1 for a payload, a byte that is
    # not used, then whether it was done. Refused, the payload starts with 0.
    def answer(command, *payload):
        return b"\x5a\xa5" + bytes([command, 1, 0, *payload]).ljust(30, b"\0")

    assert dinput_capture.claim_done(answer(0x1C, 1, 0)) is True
    assert dinput_capture.claim_done(b"\0" + answer(0x1C, 1, 0)) is True
    assert dinput_capture.claim_done(answer(0x1C, 0, 0)) is False
    # A status in place of a payload, as for a claim without a length.
    assert dinput_capture.claim_done(b"\x5a\xa5\x1c\x00\x00\x02".ljust(32, b"\0")) is False
    assert dinput_capture.claim_done(answer(0x10, 1, 0, 0, 0, 1)) is None
    assert dinput_capture.claim_done(report()) is None
    # A frame to the controller carries its length and the same checksum.
    sent = dinput_capture.frame(0x1C, b"\x01capture")
    assert sent[:5] == b"\x5a\xa5\x1c\x0a\x01" and len(sent) == 32 and sum(sent[2:31]) & 0xFF == sent[31]


def rows(gaps, **axes):
    """A capture with these microseconds between its reports. An axis is
    given as the list of its values, one for each report."""
    found, now = [], 0
    for index in range(len(gaps) + 1):
        row = {"us": now, **dict.fromkeys(dinput_capture.FIELDS, 0)}
        row.update({name: values[index] for name, values in axes.items()})
        found.append(row)
        now += gaps[index] if index < len(gaps) else 0
    return found


def check_intervals():
    gaps = [1000] * 97 + [3000, 1000, 2000]
    found = dinput_capture.interval_summary([row["us"] for row in rows(gaps)])
    assert found["reports"] == 101 and found["median"] == 1000 and found["worst"] == 3000
    # Twice the median is not late, more is.
    assert found["late"] == 1 and found["p99"] == 3000
    assert abs(found["rate"] - 100e6 / 103000) < 1e-9 and found["seconds"] == 0.103


def check_motion():
    quiet = [3, 4, 3, 5, 4, 4, 3, 4]
    # One sample apart from both neighbours is a spike. A step that stays is not.
    spike = dinput_capture.spikes([3, 4, 9000, 5, 4, -9000, 3, 4], 2000)
    assert spike == [2, 5]
    assert dinput_capture.spikes([3, 4, 9000, 9001, 9000, 4, 3], 2000) == []
    assert dinput_capture.spikes([3, 2500, 5000, 7500], 2000) == []
    assert dinput_capture.spikes([9000, 3, 4], 2000) == []
    held = rows([1000] * 7, gx=[1, 2, 2, 2, 2, 3, 3, 4], gy=[0, 0, 0, 1, 1, 1, 1, 1], ax=quiet)
    # The gyroscope held while gx and gy both stood still: reports 1 to 2, then 3 to 4.
    assert dinput_capture.longest_hold(held, dinput_capture.GYRO) == 2
    assert dinput_capture.longest_hold(held, ("gx",)) == 4
    assert dinput_capture.longest_hold(held, dinput_capture.ACCEL) == 2
    axis = dinput_capture.axis_summary(held, "gx", 2000)
    assert (axis["low"], axis["high"], axis["jump"], axis["spikes"]) == (1, 4, 1, [])
    # A quarter turn: full scale is 2000 degrees a second, held for 45 ms.
    turn = rows([1000] * 45, gz=[32767] * 46)
    assert abs(dinput_capture.turned(turn, "gz") - 90) < 0.01 and dinput_capture.turned(turn, "gx") == 0


def check_summary():
    capture = rows([1000] * 9, gx=[0, 0, 5000, 0, 0, 0, 0, 0, 0, 0], az=[4096] * 10)
    lines = dinput_capture.summary(capture, 2000)
    assert lines[0] == "10 reports in 0.01 s, 1000.0 a second"
    assert "gx spikes at, s: 0.002" in lines
    assert lines[-1] == "mean acceleration, g: ax +0.00, ay +0.00, az +1.00, length 1.00"
    assert dinput_capture.summary(capture[:2], 2000) == ["2 reports are too few to say anything."]
    with tempfile.TemporaryDirectory() as folder:
        path = Path(folder) / "capture.csv"
        dinput_capture.write_csv(path, capture)
        assert dinput_capture.read_csv(path) == capture


def check_vibration():
    # vibrate.py imports the frame from dinput_capture.py, which stands beside it.
    sys.path.insert(0, str(HERE))
    import vibrate

    command = vibrate.command((1, 2, 3, 255))
    # No report ID, the sync bytes, the command, four bytes and two for the
    # length, the levels, and the sum of all but the sync bytes.
    assert command == b"\0\x5a\xa5\x12\x06\x01\x02\x03\xff" + bytes(23) + bytes([(0x12 + 6 + 6 + 255) & 255])
    assert len(command) == 33


def main():
    check_parse()
    check_intervals()
    check_motion()
    check_summary()
    check_vibration()
    print("DInput capture: frames, intervals, spikes, held samples, turns, kept captures and the "
          "vibration command passed")


if __name__ == "__main__":
    main()
