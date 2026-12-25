"""Compare independent SI implementations and count each executed byte once."""

import sys

import diff_input
import diff_link
from machine import reference


def run(elf, application):
    app = reference(application)
    visited = set()
    cases = 0
    for suite in (diff_link, diff_input):
        counts, offsets = suite.compare(elf, app)
        print(suite.__name__, dict(counts), flush=True)
        cases += sum(counts.values())
        visited.update(offsets)
    print(f"{cases} cases agree, {len(visited)} distinct factory instruction bytes visited")


if __name__ == "__main__":
    run(*sys.argv[1:])
