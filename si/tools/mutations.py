"""Find out whether the comparisons notice a change to the sources.

    python mutations.py changes.txt test [test ...]

Each line of the first file is one change to a source of si/:

    apps/gamepad/profile/tick.c: NEAR = 200 => NEAR = 150

The text on the left must be in the file exactly once. An empty line and one
that starts with # are skipped. A test is a file of the comparisons, named
as T= of "make diff" names it.

For each change this alters the source, builds the image, runs every test and
puts the source back. A change that no test notices is a place where the
tests would let an error through, unless the change does not alter what the
code does. The tests must pass before the first change.

The Makefile runs this as "make mutations", which gives it $MAKE. The image
in OUT is that of the last change while this runs, and is built again from
the sources as they were when it ends.
"""

import os
import shlex
import signal
import subprocess
import sys
from pathlib import Path
from typing import NamedTuple

SOURCES = Path(__file__).resolve().parent.parent
SDK = SOURCES / "sdk"
PLATFORM = Path(os.environ.get("SI_PLATFORM", SDK)).resolve()


class Change(NamedTuple):
    """One line of the file of changes."""

    text: str
    source: Path
    before: str
    after: str

    @classmethod
    def parse(cls, text):
        name, colon, replacement = text.partition(": ")
        before, arrow, after = replacement.partition(" => ")
        if not colon or not arrow:
            raise ValueError(f'Not "file: text => text": {text}')
        source = (SOURCES / name).resolve()
        if not source.is_relative_to(SOURCES):
            raise ValueError(f"{name} is outside si/")
        if PLATFORM != SDK and (source.is_relative_to(SDK) or source.is_relative_to(PLATFORM)):
            raise ValueError(f"{name} requires a build with the bundled SDK")
        found = source.read_text().count(before)
        if found != 1 or before == after:
            raise ValueError(f"{name} has the text {found} times, or the change is none: {text}")
        return cls(text, source, before, after)


def make(*arguments):
    """Whether make reaches these goals, and what it printed."""
    result = subprocess.run([*shlex.split(os.environ["MAKE"]), "-C", SOURCES, *arguments],
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    return result.returncode == 0, result.stdout


def noticed(tests):
    """The tests that fail with the sources as they are now, or None when the
    sources do not build."""
    if not make("image")[0]:
        return None
    return [test for test in tests if not make("diff-file", f"T={test}")[0]]


def outcome(change, tests):
    original = change.source.read_bytes()
    try:
        change.source.write_text(original.decode().replace(change.before, change.after))
        return noticed(tests)
    finally:
        # The file is newer than its object, so the next build takes it again.
        change.source.write_bytes(original)


def main(changes, *tests):
    if not tests:
        sys.exit("Name the tests that run against each change, as in T=flashplay_profiles")
    lines = (line.strip() for line in Path(changes).read_text().splitlines())
    changes = [Change.parse(line) for line in lines if line and not line.startswith("#")]
    for goal in "image", *(f"diff-file T={test}" for test in tests):
        passed, output = make(*goal.split())
        if not passed:
            sys.exit(f"{output}\nmake {goal} fails before any change")
    # A change is put back also when this is told to end.
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(1))
    built = noticed_changes = 0
    try:
        for change in changes:
            failed = outcome(change, tests)
            built += failed is not None
            noticed_changes += bool(failed)
            result = ("does not build" if failed is None else
                      "noticed by " + ", ".join(failed) if failed else "not noticed")
            print(f"{result:<{len('noticed by ') + len(tests[0])}}  {change.text}", flush=True)
    finally:
        make("image")
    print(f"{noticed_changes} of the {built} changes that build are noticed")


if __name__ == "__main__":
    main(*sys.argv[1:])
