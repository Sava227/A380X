#!/usr/bin/env python3
"""Read the flight recorder of the flight-control law and the autopilot (native/avionics/a380x_flight_rec.inc).

  read_flight_data.py <X-Plane folder or .bin file>            the autopilot's and the pilot's flying in numbers
  read_flight_data.py <...> --csv out.csv [--from s] [--to s]  the rows as a table (--every n: one row in n)

X-Plane writes Output/A380X-XP12_flight_data.bin and the file before it, ..._flight_data.previous.bin. A row is one
frame, at most 40 a second. Times are X-Plane's simulated flight time. Angles in degrees, + = nose up, right wing
down, nose right; speeds in kt, vs in fpm, ra in ft; orders -1..1; afs_nz is the load factor the autopilot adds to 1 g.
"""
import argparse
import array
import csv
import math
import sys
from pathlib import Path

MAGIC = "A380X flight data 1 "


def read(path):
    """(columns, rows): rows as a list of tuples of float."""
    with open(path, "rb") as f:
        header = f.readline(8192).decode("ascii", "replace").rstrip("\n")
        if not header.startswith(MAGIC):
            raise SystemExit(f"{path}: not an A380X flight data file")
        columns = header[len(MAGIC):].split()
        data = array.array("f")
        body = f.read()
    size = 4 * len(columns)
    data.frombytes(body[:len(body) // size * size])   # the last row may be cut off
    if sys.byteorder == "big":
        data.byteswap()
    n = len(columns)
    return columns, [tuple(data[i:i + n]) for i in range(0, len(data), n)]


def runs(rows, test, least):
    """Stretches of at least `least` seconds for which test(row) holds and the clock runs on."""
    start, out = None, []
    for i, r in enumerate(rows):
        ok = test(r) and (start is None or 0 <= r[0] - rows[i - 1][0] < 2)
        if ok and start is None:
            start = i
        elif not ok and start is not None:
            if rows[i - 1][0] - rows[start][0] >= least:
                out.append(rows[start:i])
            start = i if test(r) else None
    if start is not None and rows[-1][0] - rows[start][0] >= least:
        out.append(rows[start:])
    return out


def reversals(seg, k, step):
    """How often a signal turns round by more than `step`, per minute."""
    turns, low, high, way = 0, seg[0][k], seg[0][k], 0
    for r in seg:
        v = r[k]
        low, high = min(low, v), max(high, v)
        if way >= 0 and v < high - step:
            turns += way > 0
            way, low = -1, v
        elif way <= 0 and v > low + step:
            turns += way < 0
            way, high = 1, v
        if way > 0:
            low = v
        if way < 0:
            high = v
    return 60 * turns / max(seg[-1][0] - seg[0][0], 1e-3)


def rms(values):
    values = list(values)
    m = sum(values) / len(values)
    return math.sqrt(sum((v - m) ** 2 for v in values) / len(values))


def report(columns, rows):
    c = {name: i for i, name in enumerate(columns)}

    def line(name, seg):
        v = lambda n: [r[c[n]] for r in seg]
        frames = len(seg) / max(seg[-1][0] - seg[0][0], 1e-3)
        print(f"{name:10s} {seg[0][0]:8.0f}..{seg[-1][0]:<8.0f} {sum(v('ias')) / len(seg):4.0f} kt  nz {min(v('nz')):5.2f}..{max(v('nz')):4.2f}"
              f"  q rms {rms(v('q')):5.2f}  bank {min(v('phi')):6.1f}..{max(v('phi')):5.1f}"
              f"  elevator turns {reversals(seg, c['elevator'], 1.0):5.1f}/min  aileron turns {reversals(seg, c['aileron_r'], 1.0):5.1f}/min"
              f"  trim {seg[0][c['trim']]:+.3f}..{seg[-1][c['trim']]:+.3f}  {frames:3.0f} rows/s")

    print(f"{len(rows)} rows, {rows[0][0]:.0f} to {rows[-1][0]:.0f} s")
    air = lambda r: not r[c["on_ground"]]
    for seg in runs(rows, lambda r: air(r) and r[c["ap"]] > 0, 20):
        line("autopilot", seg)
    for seg in runs(rows, lambda r: air(r) and r[c["ap"]] <= 0, 20):
        line("by hand", seg)
    for i in range(1, len(rows)):
        a, b = rows[i - 1], rows[i]
        if air(a) and not air(b) and 0 <= b[0] - a[0] < 1:
            back = [r for r in rows[max(0, i - 400):i] if a[0] - r[0] < 1.5]
            hard = max(r[c["nz"]] for r in rows[i:i + 40])
            print(f"touchdown at {b[0]:.1f} s: {a[c['vs']]:.0f} fpm, {a[c['ias']]:.0f} kt, pitch {a[c['theta']]:.1f}, bank {a[c['phi']]:.1f}, "
                  f"{hard:.2f} g, autopilot {'on' if a[c['ap']] > 0 else 'off'}, LAND {'yes' if a[c['afs_land']] > 0 else 'no'}, "
                  f"localizer {a[c['ils_dev_lat']]:+.2f}, pitch order before it {min(r[c['order_p']] for r in back):+.2f}..{max(r[c['order_p']] for r in back):+.2f}")
        if not air(a) and air(b) and 0 <= b[0] - a[0] < 1 and b[c["ias"]] > 100:
            print(f"lift-off at {b[0]:.1f} s: {b[c['ias']]:.0f} kt, pitch {b[c['theta']]:.1f}, mass {b[c['mass']] / 1000:.0f} t, trim {b[c['trim']]:+.3f}")


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("source", type=Path)
    p.add_argument("--csv", type=Path)
    p.add_argument("--from", dest="start", type=float, default=-math.inf)
    p.add_argument("--to", dest="end", type=float, default=math.inf)
    p.add_argument("--every", type=int, default=1)
    a = p.parse_args()
    source = a.source
    if source.is_dir():
        source = next((q for q in (source / "Output/A380X-XP12_flight_data.bin", source / "A380X-XP12_flight_data.bin") if q.is_file()), None)
        if not source:
            p.error("no A380X-XP12_flight_data.bin there")
    columns, rows = read(source)
    rows = [r for r in rows if a.start <= r[0] <= a.end]
    if not rows:
        raise SystemExit("no rows")
    if a.csv:
        with open(a.csv, "w", newline="") as f:
            w = csv.writer(f)
            w.writerow(columns)
            w.writerows([f"{v:.6g}" for v in r] for r in rows[::max(1, a.every)])
        print(f"{a.csv}: {len(rows[::max(1, a.every)])} rows")
    else:
        report(columns, rows)


if __name__ == "__main__":
    main()
