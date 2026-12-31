#!/usr/bin/env python3
"""How much of the graphics processor each program takes (macOS on Apple silicon). It only reads the system's counters.

    python3 gpu_share.py [seconds, 5]

X-Plane is one line. The cockpit displays are drawn by the aircraft's A380XDisplayHost through a "com.apple.WebKit"
process; every other program with web pages has one of its own, so close those first.
"""
from __future__ import annotations

import re
import subprocess
import sys
import time


def counters() -> dict[tuple[int, str], int]:
    """GPU time so far in ns by (process id, name): one entry for each connection a process has to the driver."""
    out = subprocess.run(['ioreg', '-rw0', '-c', 'AGXDeviceUserClient'], capture_output=True, text=True, check=True).stdout
    spent: dict[tuple[int, str], int] = {}
    for entry in out.split('+-o ')[1:]:
        owner = re.search(r'"IOUserClientCreator" = "pid (\d+), ([^"]*)"', entry)
        if owner:
            key = int(owner[1]), owner[2]
            spent[key] = spent.get(key, 0) + sum(map(int, re.findall(r'"accumulatedGPUTime"=(\d+)', entry)))
    return spent


def main() -> int:
    seconds = float(sys.argv[1]) if len(sys.argv) > 1 else 5.0
    before, start = counters(), time.monotonic()
    time.sleep(seconds)
    after, elapsed = counters(), time.monotonic() - start
    if not after:
        print('no counters here: this needs macOS on Apple silicon')
        return 1
    share = {key: (value - before.get(key, 0)) / 1e7 / elapsed for key, value in after.items()}
    for (pid, name), percent in sorted(share.items(), key=lambda item: -item[1]):
        if percent >= .05:
            print(f'{percent:5.1f} %  {name} ({pid})')
    return 0


if __name__ == '__main__':
    sys.exit(main())
