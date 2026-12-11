#!/usr/bin/env python3
"""Long-run frame-rate soak of the aircraft-local display helper (GitHub issue #21: PFD down to ~3 fps after an hour).

Starts one A380XDisplayHost with its own shared memory, publishes a moving flight state at --rate Hz (pitch, roll,
heading, speed, altitude and position change continuously, as in a turning climb), and once per --interval
seconds logs, for each PFD / ND view, the frames the helper delivered per second, plus the helper's and its
WebKit WebContent processes' memory and CPU. Nothing in X-Plane is started or touched.

    python3 soak_xp_kit_displays.py <staging folder with A380XDisplayHost and xp-kit/> --minutes 75 --output soak.jsonl

--shared fd hands the helper the region as the plugin does since 2026-11-29: an unlinked, memory-only POSIX shared
memory object inherited as a descriptor ("fd:N"); --shared file (default) uses a /tmp file as before.
"""
from __future__ import annotations

import argparse
import ctypes as C
import json
import math
import mmap
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
from probe_nd_quality import ADIRS, XP, fixture, load_transport  # noqa: E402


def processes(helper_pid: int) -> list[dict]:
    """The helper and the WebKit processes it spawned (WebContent / GPU / Networking), by parent pid."""
    out = subprocess.run(['ps', '-axo', 'pid=,ppid=,rss=,time=,comm='], capture_output=True, text=True).stdout
    rows = []
    for line in out.splitlines():
        parts = line.split(None, 4)
        if len(parts) < 5:
            continue
        pid, ppid, rss, cpu, comm = int(parts[0]), int(parts[1]), int(parts[2]), parts[3], parts[4]
        if pid == helper_pid or 'com.apple.WebKit' in comm:
            seconds = sum(float(x) * 60 ** i for i, x in enumerate(reversed(cpu.replace('-', ':').split(':'))))
            rows.append(dict(pid=pid, ppid=ppid, rss_mb=round(rss / 1024, 1), cpu_s=seconds, name=comm.rsplit('/', 1)[-1]))
    return rows


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('staging', type=Path)
    parser.add_argument('--transport', type=Path, default=ROOT / 'tools/xp_kit_transport.py')
    parser.add_argument('--minutes', type=float, default=75)
    parser.add_argument('--interval', type=float, default=60)
    parser.add_argument('--rate', type=float, default=60)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--shared', choices=('file', 'fd'), default='file')
    args = parser.parse_args()
    transport = load_transport(args.transport)
    Shared = transport.Shared
    state = fixture()
    values = state['values']
    inherited: tuple[int, ...] = ()
    if args.shared == 'fd':
        import _posixshmem
        shm_name = f'/a380x-soak-{os.getpid()}'
        descriptor = _posixshmem.shm_open(shm_name, os.O_CREAT | os.O_EXCL | os.O_RDWR, mode=0o600)
        os.ftruncate(descriptor, C.sizeof(Shared))
        _posixshmem.shm_unlink(shm_name)
        memory = mmap.mmap(descriptor, C.sizeof(Shared))
        name, inherited = f'fd:{descriptor}', (descriptor,)
    else:
        descriptor, name = tempfile.mkstemp(prefix='a380x-soak-', dir='/tmp')
        os.ftruncate(descriptor, C.sizeof(Shared))
        memory = mmap.mmap(descriptor, C.sizeof(Shared))
        os.close(descriptor)
    shared = Shared.from_buffer(memory)
    shared.magic, shared.version = 0x58333830, transport.VERSION
    sequence = 0

    def send() -> None:
        nonlocal sequence
        payload = json.dumps(state, separators=(',', ':'), allow_nan=False).encode()
        sequence += 2
        shared.state_seq = sequence - 1
        shared.state = payload
        shared.state_size = len(payload)
        shared.state_time = time.clock_gettime(time.CLOCK_MONOTONIC)
        shared.state_seq = sequence

    sd = b'{"powered":true,"page":6,"more":false,"vars":{}}'
    shared.sd.json, shared.sd.size, shared.sd.sequence = sd, len(sd), 2
    values['sim/flightmodel/failures/onground_any'] = 0
    values['sim/time/paused'] = 0
    send()
    log = args.output.open('w')
    err = args.output.with_suffix('.stderr.log').open('w')
    proc = subprocess.Popen([str(args.staging / 'A380XDisplayHost'), name, str(args.staging / 'xp-kit'), str(XP) + '/'],
                            stdout=err, stderr=err, pass_fds=inherited)
    lat0, lon0 = state['nav']['lat'], state['nav']['lon']
    start = time.monotonic()
    next_report = start + args.interval
    last_frames = [int(shared.frame_seq[v]) // 2 for v in range(4)]
    last_time = start
    tick = 0
    try:
        while time.monotonic() - start < args.minutes * 60:
            if proc.poll() is not None:
                print(json.dumps(dict(event='helper exited', code=proc.returncode)), file=log, flush=True)
                return 1
            t = tick / args.rate
            heading = (55 + 3 * t) % 360          # a slow continuous turn
            pitch, roll = 2.5 + 2 * math.sin(t / 3), 20 * math.sin(t / 7)
            for n in (1, 2, 3):
                values[ADIRS + f'ir{n}_heading_deg'] = heading
                values[ADIRS + f'ir{n}_track_deg'] = heading
                values[ADIRS + f'ir{n}_pitch_deg'] = pitch
                values[ADIRS + f'ir{n}_roll_deg'] = roll
                values[ADIRS + f'ir{n}_vertical_speed_fpm'] = 1500 + 500 * math.sin(t / 5)
                values[ADIRS + f'adr{n}_altitude_ft'] = 5000 + 25 * t % 30000
                values[ADIRS + f'ir{n}_latitude_deg'] = lat0 + 0.01 * math.sin(t / 60)
                values[ADIRS + f'ir{n}_longitude_deg'] = lon0 + 0.01 * math.cos(t / 60)
            state['nav']['lat'] = lat0 + 0.01 * math.sin(t / 60)
            state['nav']['lon'] = lon0 + 0.01 * math.cos(t / 60)
            state['nav']['zulu'] = 32000 + t
            values['sim/time/total_flight_time_sec'] = t
            send()
            tick += 1
            now = time.monotonic()
            if now >= next_report:
                frames = [int(shared.frame_seq[v]) // 2 for v in range(4)]
                elapsed = now - last_time
                fps = [round((f - l) / elapsed, 1) for f, l in zip(frames, last_frames)]
                row = dict(minute=round((now - start) / 60, 2), fps_pfd=fps[0:2], fps_nd=fps[2:4],
                           input_hz=round(args.rate, 1), errors=int(shared.errors),
                           processes=processes(proc.pid))
                print(json.dumps(row), file=log, flush=True)
                last_frames, last_time, next_report = frames, now, now + args.interval
            time.sleep(max(0.0, start + tick / args.rate - time.monotonic()))
    finally:
        proc.terminate()
        try:
            proc.wait(5)
        except subprocess.TimeoutExpired:
            proc.kill()
        if inherited:
            os.close(descriptor)
        else:
            os.unlink(name)
    return 0


if __name__ == '__main__':
    sys.exit(main())
