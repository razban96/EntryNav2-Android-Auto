#!/usr/bin/env python3
# Copyright (c) 2026 Jiraiya43
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""No file or socket the car's programs open is left to the programs they start.

The service starts BMW's own tools (LayerManagerControl, mount, the loader) from several threads: a descriptor opened
without close-on-exec at that moment stays open in them. Every fopen() must ask for it ("e"), every open() with
O_CLOEXEC, every socket(), socketpair() and accept4() with SOCK_CLOEXEC; accept(), pipe(), creat() and epoll_create()
cannot, and are not used. tests/test_no_inherit.cpp checks what a program started really receives.
"""

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CALL = re.compile(r"(?<![\w.>:])(?:::)?(fopen|open|openat|socket|socketpair|accept4|accept|pipe|creat|epoll_create)\(")
NEVER = {"pipe", "creat", "epoll_create"}


def without_comments(text):
    return re.sub(
        r'"(?:\\.|[^"\\])*"|//[^\n]*|/\*.*?\*/',
        lambda m: m.group() if m.group().startswith('"') else re.sub(r"[^\n]", " ", m.group()),
        text,
        flags=re.DOTALL,
    )


def arguments(text, start):
    """What stands between the parentheses opened just before start."""
    depth = 1
    for at in range(start, len(text)):
        depth += {"(": 1, ")": -1}.get(text[at], 0)
        if depth == 0:
            return text[start:at]
    return text[start:]


def leaks(text):
    """The calls of text that leave a descriptor to a started program: (line, call)."""
    text = without_comments(text)
    found = []
    for call in CALL.finditer(text):
        name, given = call.group(1), arguments(text, call.end())
        if name == "fopen":
            mode = re.search(r'"([^"]*)"\s*$', given)
            leaking = not mode or "e" not in mode.group(1)
        elif name in ("open", "openat"):
            leaking = "O_" in given and "O_CLOEXEC" not in given  # without a flag: a method of ours
        elif name in NEVER:
            leaking = True
        elif name == "accept":
            leaking = given.count(",") == 2  # else a method of ours
        else:
            leaking = "SOCK_" in given and "SOCK_CLOEXEC" not in given
        if leaking:
            found.append((text.count("\n", 0, call.start()) + 1, " ".join(f"{name}({given})".split())))
    return found


def main():
    # The rule itself, on what it must and must not catch.
    bad = 'fopen(p, "r");\nopen(p, O_RDONLY);\n::socket(AF_UNIX, SOCK_STREAM, 0);\npipe(p);\naccept(s, a, n);'
    good = 'fopen(p, "re");\n// open(p, O_RDONLY)\nopen(p,\n O_RDONLY | O_CLOEXEC);\nreader.open(pid);\naccept();'
    if [line for line, _ in leaks(bad)] != [1, 2, 3, 4, 5] or leaks(good):
        print("FAIL close-on-exec: the check itself", leaks(bad), leaks(good))
        return 1
    files = 0
    failures = []
    for folder in ("core", "platform", "hmiapp", "tools"):
        for path in sorted((ROOT / folder).rglob("*.[ch]pp")):
            files += 1
            for line, call in leaks(path.read_text(encoding="utf-8")):
                failures.append(f"{path.relative_to(ROOT)}:{line}: {call}")
    for failure in failures:
        print(f"FAIL close-on-exec: {failure}")
    if failures:
        return 1
    print(f"PASS close-on-exec: every file and socket opened in {files} sources")
    return 0


if __name__ == "__main__":
    sys.exit(main())
