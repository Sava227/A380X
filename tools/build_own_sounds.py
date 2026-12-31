#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The project's own cockpit and system sounds, computed: no recording is in them, so they may go wherever the source goes
(docs/OWN_SOUNDS.md). They play where FlyByWire's sound pack is missing, that is in every public copy of the aircraft.

    python3 tools/build_own_sounds.py                        write native/avionics/sounds/own, elec_*.pcm, seatbelt_chime.wav
    python3 tools/build_own_sounds.py --check                compare them with what this file computes, write nothing
    python3 tools/build_own_sounds.py --controls <aircraft>  read again which controls the cockpit has, and where

A click is what a knock leaves behind: the parts that were hit ring in their own tones, high ones a few milliseconds, low ones
some tens, a crack of noise marks the contact itself, bodies bounce, and the flight deck answers with a dozen reflections and a
short tail. `Take` puts such knocks in a row; each sound has several takes, so that no two presses are alike. A running sound
(`Loop`) is written as a spectrum and turned into a wave, so its end runs into its beginning. The random numbers start from the
name of the sound: every run gives the same files.

Loudness: `loud` is what an ear gets (A-weighted; a click's loudest 35 ms, a loop's average) in dB below full scale. The levels
were set beside the sounds the aircraft has with FlyByWire's pack, by measuring them; no curve and no sample came from there.

tools/own_sound_controls.txt lists the controls: read from the click areas of our cockpit object, with the place of each. `fill`
marks those that X-Plane plays by itself where the A330 list is in use (docs/A330_SOUND_FILL.md): ours stay silent there.
"""
from __future__ import annotations

import argparse
import math
import re
import struct
import sys
import zlib
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[1]
SOUNDS = ROOT / "native/avionics/sounds"
CONTROLS = Path(__file__).resolve().with_name("own_sound_controls.txt")
RATE = 44100


# ---------------------------------------------------------------------------------------------- knocks
def gain(db):
    return 10.0 ** (db / 20.0)


def dice(name: str) -> np.random.RandomState:
    return np.random.RandomState(zlib.crc32(name.encode()))   # this generator's numbers never change between versions


def through(x, response, rate=RATE):
    n = 1 << math.ceil(math.log2(2 * len(x)))
    return np.fft.irfft(np.fft.rfft(x, n) * response(np.fft.rfftfreq(n, 1.0 / rate)), n)[:len(x)]


def low(x, hz, order=1):
    return through(x, lambda f: (1.0 / (1.0 + 1j * f / hz)) ** order)


def high(x, hz, order=1):
    return through(x, lambda f: (1j * f / hz / (1.0 + 1j * f / hz)) ** order)


class Body:
    """A part that can be hit: `count` tones between two pitches. At 1 kHz one has died to 1/e after `ring` ms, lower ones last longer
    (`damp`); tilt: how much of the blow the high ones take."""

    def __init__(self, rng, count, lowest, highest, ring, tilt=0.0, damp=0.6):
        self.rng = rng
        self.hz = lowest * (highest / lowest) ** ((np.arange(count) + rng.uniform(0.1, 0.9, count)) / count)
        self.tau = ring / 1000.0 * (1000.0 / self.hz) ** damp * rng.uniform(0.7, 1.4, count)
        self.amp = rng.choice((-1.0, 1.0), count) * rng.uniform(0.35, 1.0, count) * (self.hz / 1000.0) ** tilt

    def ringing(self, n, amp, rate=RATE):
        t = np.arange(n) / rate
        amp = amp / np.sqrt((amp ** 2).sum())
        return (amp[:, None] * np.exp(-t / self.tau[:, None]) * np.sin(2 * np.pi * self.hz[:, None] * t)).sum(0)

    def hit(self, n, width):
        """The blow lasts `width` ms: a soft one leaves the high tones asleep. No two hit the same spot."""
        x = self.ringing(n, self.amp * self.rng.uniform(0.5, 1.5, len(self.amp)))
        k = int(round(width / 1000.0 * RATE))
        if k > 1:
            push = np.sin(np.pi * (np.arange(k) + 0.5) / k)
            x = np.convolve(x, push / push.sum())[:n]
        return x


class Take:
    def __init__(self, name, seconds):
        self.rng = dice(name)
        self.n = int(seconds * RATE)
        self.x = np.zeros(self.n)

    def metal(self, *numbers, **more):
        return Body(self.rng, *numbers, **more)

    def base(self, count, lowest, highest, ring, tilt=0.0):   # the panel behind: low, and dead soon
        return Body(self.rng, count, lowest, highest, ring, tilt, damp=0.25)

    def about(self, value, spread=0.2):
        return value * self.rng.uniform(1.0 - spread, 1.0 + spread)

    def put(self, t, y):
        i = int(t * RATE)
        m = min(self.n - i, len(y))
        if m > 0:
            self.x[i:i + m] += y[:m]

    def hit(self, t, db, body, width=0.08):
        n = self.n - int(t * RATE)
        if n > 0:
            self.put(t, gain(db + self.rng.uniform(-1.0, 1.0)) * body.hit(n, width))

    def crack(self, t, db, ms, lowest, highest, after=-20.0):
        """The noise of the contact: gone after a few times `ms`; `after`: what goes on rattling among small parts."""
        n = int((0.07 * ms + 0.012) * RATE)
        s = np.arange(n) / RATE * 1000.0 / ms
        y = self.rng.standard_normal(n) * (np.exp(-s) + gain(after) * np.exp(-s / (14.0 if after < -15.0 else 26.0)))
        y = high(low(y, highest, 2), lowest, 2)
        self.put(t, gain(db) * y / np.abs(y).max())

    def rattle(self, t, seconds, db, body, rate):
        """A part slides or turns in its guide: small knocks, `rate` a second, no two alike."""
        for at in np.sort(self.rng.uniform(0.0, 1.0, max(3, int(rate * seconds)))):
            level = db - 7.0 * abs(self.rng.standard_normal())
            self.put(t + at * seconds, gain(level) * math.sqrt(math.sin(math.pi * at)) * body.hit(int(0.02 * RATE), 0.08))


def flight_deck():
    """How the room answers a knock: early reflections at -13 dB together, a tail at -21 dB that is gone in a quarter of a second."""
    rng = dice("flight deck")
    n = int(0.26 * RATE)
    answer = np.zeros(n)
    for _ in range(16):
        t = rng.uniform(0.0011, 0.022)
        y = np.zeros(200)
        y[0] = 1.0
        y = low(y, rng.uniform(2500.0, 7000.0))
        i = int(t * RATE)
        answer[i:i + 200] += rng.choice((-1.0, 1.0)) * 0.13 * math.exp(-t / 0.009) * rng.uniform(0.3, 1.0) * y / np.abs(y).max()
    t = np.arange(n) / RATE
    for lowest, highest, seconds, level in ((90, 700, 0.24, 0.0060), (700, 3000, 0.17, 0.0050), (3000, 9000, 0.11, 0.0039)):
        y = high(low(rng.standard_normal(n), highest, 2), lowest, 2)
        answer += level * y / np.sqrt((y ** 2).mean()) * np.clip((t - 0.003) / 0.012, 0, 1) * np.exp(-6.9 * t / seconds)
    return answer


def in_the_flight_deck(x, answer=[]):
    if not answer:
        answer.append(flight_deck())
    n = 1 << math.ceil(math.log2(len(x) + len(answer[0])))
    return x + np.fft.irfft(np.fft.rfft(x, n) * np.fft.rfft(answer[0], n), n)[:len(x)]


# ---------------------------------------------------------------------------------------------- one sound after the other
CLICKS, LOOPS = {}, {}


def click(name, takes, loud, room=True, rate=RATE):
    return lambda make: CLICKS.setdefault(name, (make, takes, loud, room, rate)) and make


def loop(name, seconds, rate, loud):
    return lambda make: LOOPS.setdefault(name, (make, seconds, rate, loud)) and make


@click("push_in", 4, -24)          # square button of the overhead panel: its switch snaps, the cap meets its stop, the finger leaves
def push_in(name):
    s = Take(name, 0.24)
    cap, panel = s.metal(18, 420, 9000, 2.4, 0.15), s.base(7, 110, 480, 6.8)
    s.hit(0.004, -33, panel, 3.0)
    t = s.about(0.030)
    s.hit(t, 0, cap, 0.03); s.crack(t, 3, 0.45, 2000, 10000)
    t += s.about(0.0042)
    s.hit(t, -5, cap, 0.12); s.hit(t, -22, panel, 0.9); s.crack(t, -7, 0.5, 1200, 7000)
    t += s.about(0.0085)
    s.hit(t, -17, cap, 0.15)
    t = s.about(0.150, 0.12)
    s.hit(t, -19, cap, 0.1); s.crack(t, -19, 0.3, 2000, 8000)
    return s


@click("push_out", 4, -29)
def push_out(name):
    s = Take(name, 0.20)
    cap, panel = s.metal(16, 380, 7800, 2.6), s.base(6, 130, 520, 6.0)
    s.hit(0.003, -29, panel, 2.2)
    t = s.about(0.016)
    s.hit(t, -6, cap, 0.05); s.crack(t, -4, 0.3, 2500, 9000)
    t += s.about(0.0056)
    s.hit(t, 0, cap, 0.09); s.hit(t, -20, panel, 0.8); s.crack(t, -2, 0.4, 1500, 8000)
    t += s.about(0.0085)
    s.hit(t, -13, cap, 0.12)
    s.hit(t + s.about(0.0065), -20, cap, 0.15)
    return s


@click("small_in", 4, -31)         # glareshield, EFIS, clock: a lighter button
def small_in(name):
    s = Take(name, 0.13)
    cap, panel = s.metal(12, 700, 7000, 1.5), s.base(6, 190, 700, 3.8)
    s.hit(0.003, -32, panel, 2.0)
    t = s.about(0.010)
    s.hit(t, 0, cap, 0.06); s.crack(t, -3, 0.3, 1800, 8000)
    t += s.about(0.0026)
    s.hit(t, -6, cap, 0.18); s.hit(t, -22, panel, 0.7)
    return s


@click("small_out", 3, -37)
def small_out(name):
    s = Take(name, 0.12)
    cap = s.metal(11, 850, 7600, 1.3, 0.05)
    t = s.about(0.007)
    s.hit(t, 0, cap, 0.06); s.crack(t, -5, 0.25, 2200, 9000)
    s.hit(t + s.about(0.0034), -7, cap, 0.15)
    return s


@click("key", 6, -34)              # keyboards: a rubber dome under a cap, and the cap coming back
def key(name):
    s = Take(name, 0.15)
    cap, board = s.metal(11, 560, 4800, 2.0, -0.25), s.base(6, 150, 560, 4.5)
    s.hit(0.002, -31, board, 3.0)
    t = s.about(0.012)
    s.hit(t, 0, cap, 0.16); s.hit(t, -20, board, 1.2); s.crack(t, -8, 0.5, 1000, 6000)
    t += s.about(0.060)
    s.hit(t, -13, cap, 0.12); s.crack(t, -20, 0.3, 1500, 7000)
    return s


@click("detent", 5, -25)           # rotary selector: a ball falls into the next notch
def detent(name):
    s = Take(name, 0.14)
    ball, knob = s.metal(16, 1500, 12500, 2.4, 0.2), s.base(7, 260, 1300, 3.4, -0.2)
    s.rattle(0.001, 0.008, -24, ball, 700)
    t = s.about(0.010)
    s.hit(t, 0, ball, 0.03); s.crack(t, 1, 0.3, 3000, 14000); s.hit(t, -20, knob, 0.25)
    t += s.about(0.0036)
    s.hit(t, -7, ball, 0.05)
    s.hit(t + s.about(0.0090), -20, ball, 0.08)
    return s


@click("tick", 5, -33)             # small knobs that turn without end
def tick(name):
    s = Take(name, 0.09)
    ball, knob = s.metal(12, 1500, 9500, 1.4), s.base(6, 320, 1200, 2.2, -0.2)
    t = s.about(0.005)
    s.hit(t, 0, ball, 0.04); s.crack(t, -4, 0.22, 2600, 11000); s.hit(t, -21, knob, 0.4)
    s.hit(t + s.about(0.0030), -10, ball, 0.08)
    return s


@click("switch", 5, -22)           # toggle lever: over its spring and against the stop
def switch(name):
    s = Take(name, 0.18)
    lever, panel = s.metal(18, 620, 10500, 2.9, 0.1), s.base(7, 160, 640, 6.8)
    s.hit(0.002, -33, panel, 1.5)
    t = s.about(0.010)
    s.hit(t, -12, lever, 0.05); s.crack(t, -12, 0.2, 2500, 9000)
    t += s.about(0.0090)
    s.hit(t, 0, lever, 0.03); s.crack(t, 2, 0.35, 2000, 12000); s.hit(t, -19, panel, 0.6)
    t += s.about(0.0052)
    s.hit(t, -9, lever, 0.06)
    s.hit(t + s.about(0.0110), -19, lever, 0.08)
    return s


@click("selector", 4, -21)         # the heavy ones: engine start, inertial references
def selector(name):
    s = Take(name, 0.20)
    ball, panel = s.metal(18, 900, 9500, 3.6, 0.05), s.base(8, 170, 850, 6.8, -0.1)
    s.rattle(0.001, 0.018, -22, ball, 500)
    t = s.about(0.020)
    s.hit(t, 0, ball, 0.04); s.crack(t, 1, 0.4, 2200, 12000, -14); s.hit(t, -22, panel, 0.4)
    t += s.about(0.0048)
    s.hit(t, -5, ball, 0.07); s.crack(t, -6, 0.3, 2000, 9000)
    s.hit(t + s.about(0.0130), -17, ball, 0.1)
    return s


@click("guard_move", 3, -36)       # a cover leaves its place: hinge and spring
def guard_move(name):
    s = Take(name, 0.16)
    shell = s.metal(12, 900, 7000, 2.0)
    s.hit(0.003, 0, shell, 0.06); s.crack(0.003, -4, 0.3, 2000, 9000)
    s.rattle(0.006, 0.09, -14, shell, 140)
    return s


@click("guard_open", 3, -25)       # ... stands open
def guard_open(name):
    s = Take(name, 0.22)
    shell, panel = s.metal(15, 700, 8000, 3.0), s.base(6, 180, 700, 6.0)
    t = 0.003
    s.hit(t, 0, shell, 0.06); s.crack(t, -3, 0.5, 1800, 9000, -14); s.hit(t, -21, panel, 0.6)
    for gap, db in ((0.021, -7), (0.017, -12), (0.011, -18), (0.008, -23)):
        t += s.about(gap)
        s.hit(t, db, shell); s.crack(t, db - 5, 0.4, 1800, 8000)
    return s


@click("guard_shut", 3, -22)       # ... falls on its panel
def guard_shut(name):
    s = Take(name, 0.22)
    shell, panel = s.metal(16, 560, 7500, 3.2, -0.05), s.base(7, 140, 600, 8.2)
    t = 0.003
    s.hit(t, 0, shell, 0.05); s.crack(t, 0, 0.5, 1500, 9000, -14); s.hit(t, -16, panel, 0.6)
    for gap, db in ((0.013, -6), (0.010, -12), (0.007, -18)):
        t += s.about(gap)
        s.hit(t, db, shell); s.crack(t, db - 4, 0.4, 1500, 8000)
    return s


@click("breaker_out", 3, -24)
def breaker_out(name):
    s = Take(name, 0.15)
    stem, panel = s.metal(14, 800, 9000, 2.2, 0.1), s.base(6, 210, 800, 4.5)
    t = s.about(0.006)
    s.hit(t, 0, stem, 0.04); s.crack(t, 0, 0.4, 1800, 11000); s.hit(t, -21, panel, 0.5)
    t += s.about(0.0058)
    s.hit(t, -6, stem); s.crack(t, -9, 0.3, 2000, 9000)
    return s


@click("breaker_in", 3, -22)
def breaker_in(name):
    s = Take(name, 0.16)
    stem, panel = s.metal(15, 640, 8500, 2.6), s.base(7, 170, 720, 6.0)
    s.hit(0.003, -18, stem, 0.3)
    t = s.about(0.017)
    s.hit(t, 0, stem, 0.04); s.crack(t, 1, 0.4, 1600, 11000); s.hit(t, -19, panel, 0.6)
    s.hit(t + s.about(0.0044), -9, stem, 0.1)
    return s


@click("knob_push", 3, -26)        # FCU: the whole knob goes in ...
def knob_push(name):
    s = Take(name, 0.20)
    knob, panel = s.metal(15, 480, 7000, 3.0, -0.05), s.base(7, 150, 620, 6.8)
    s.rattle(0.002, 0.026, -25, knob, 400)
    t = s.about(0.026)
    s.hit(t, -9, knob, 0.06); s.crack(t, -8, 0.3, 2200, 9000)
    t += s.about(0.016)
    s.hit(t, 0, knob, 0.07); s.crack(t, -1, 0.4, 1500, 9000); s.hit(t, -22, panel, 0.8)
    s.hit(t + s.about(0.007), -12, knob, 0.1)
    return s


@click("knob_pull", 3, -26)        # ... or comes out
def knob_pull(name):
    s = Take(name, 0.20)
    knob, panel = s.metal(15, 560, 8200, 2.8, 0.05), s.base(6, 170, 660, 6.0)
    s.rattle(0.002, 0.036, -23, knob, 350)
    t = s.about(0.040)
    s.hit(t, 0, knob, 0.05); s.crack(t, 0, 0.35, 2000, 10000); s.hit(t, -24, panel, 0.7)
    t += s.about(0.011)
    s.hit(t, -7, knob, 0.07); s.crack(t, -8, 0.3, 2000, 9000)
    return s


@click("master", 4, -21)           # engine master lever: lifted over its gate, dropped behind it
def master(name):
    s = Take(name, 0.24)
    lever, pedestal = s.metal(18, 620, 8800, 3.4), s.base(8, 130, 620, 9.0)
    t = 0.004
    s.hit(t, -9, lever, 0.06); s.crack(t, -9, 0.3, 2000, 9000)
    s.rattle(t + 0.004, 0.050, -20, lever, 160)
    t = s.about(0.062)
    s.hit(t, 0, lever, 0.05); s.crack(t, 0, 0.45, 1600, 10000, -14); s.hit(t, -20, pedestal, 0.7)
    t += s.about(0.0085)
    s.hit(t, -6, lever)
    s.hit(t + s.about(0.0150), -15, lever, 0.1)
    return s


@click("flap_lever", 4, -17)       # the lever's pin drops into the gate
def flap_lever(name):
    s = Take(name, 0.34)
    lever, pedestal = s.metal(18, 520, 8500, 4.5, -0.1), s.base(10, 85, 520, 16.5)
    s.rattle(0.002, 0.048, -18, lever, 210)
    t = s.about(0.050)
    s.hit(t, 0, lever, 0.05); s.crack(t, 1, 0.5, 1200, 11000, -13); s.hit(t, -17, pedestal, 0.8)
    t += s.about(0.0120)
    s.hit(t, -5, lever); s.hit(t, -21, pedestal, 1.0); s.crack(t, -8, 0.4, 1500, 8000)
    s.hit(t + s.about(0.0260), -14, lever, 0.12)
    return s


@click("gear_lever", 3, -17)       # pulled out of its lock, moved, home again
def gear_lever(name):
    s = Take(name, 0.50)
    lever, panel = s.metal(20, 700, 9500, 4.2, 0.05), s.base(9, 110, 640, 13.5)
    t = s.about(0.030)
    s.hit(t, -3, lever, 0.05); s.crack(t, -2, 0.4, 1800, 11000, -14); s.hit(t, -26, panel, 0.6)
    s.rattle(t + 0.01, 0.20, -19, lever, 130)
    t = s.about(0.255, 0.08)
    s.hit(t, 0, lever, 0.04); s.crack(t, 1, 0.5, 1600, 11000, -13); s.hit(t, -20, panel, 0.8)
    t += s.about(0.0100)
    s.hit(t, -5, lever, 0.07)
    t += s.about(0.0210)
    s.hit(t, -12, lever, 0.1); s.crack(t, -14, 0.3, 2000, 9000)
    return s


@click("park_brake", 3, -17)       # a handle turned against its spring until it locks
def park_brake(name):
    s = Take(name, 0.32)
    handle, pedestal = s.metal(16, 360, 6800, 5.0, -0.15), s.base(9, 95, 480, 15.0)
    s.rattle(0.002, 0.090, -21, handle, 100)
    s.hit(s.about(0.030), -13, handle, 0.1)
    t = s.about(0.100, 0.1)
    s.hit(t, 0, handle); s.crack(t, -2, 0.5, 900, 8000, -14); s.hit(t, -18, pedestal, 1.0)
    t += s.about(0.0130)
    s.hit(t, -7, handle, 0.12); s.hit(t, -24, pedestal, 1.0)
    return s


@click("handle", 3, -28)           # flaps of the hand rests, drawers: a plastic part swings against a stop
def handle_part(name):
    s = Take(name, 0.28)
    shell, wall = s.metal(14, 420, 5200, 3.4, -0.2), s.base(8, 110, 480, 10.5)
    s.rattle(0.002, 0.10, -20, shell, 120)
    t = s.about(0.110, 0.1)
    s.hit(t, 0, shell, 0.12); s.crack(t, -6, 0.5, 1000, 7000); s.hit(t, -18, wall, 1.0)
    s.hit(t + s.about(0.0140), -9, shell, 0.15)
    return s


@click("soft_stop", 3, -31)        # padded furniture at the end of its way
def soft_stop(name):
    s = Take(name, 0.24)
    shell, wall = s.metal(12, 300, 3200, 3.6, -0.4), s.base(8, 85, 380, 12.0)
    s.hit(0.004, 0, shell, 0.5); s.hit(0.004, -15, wall, 2.5); s.crack(0.004, -14, 0.8, 600, 3500)
    s.hit(0.004 + s.about(0.0190), -10, shell, 0.5)
    return s


@click("latch", 3, -24)            # metal bolt: window, compartment, fire pushbutton
def latch(name):
    s = Take(name, 0.26)
    bolt, wall = s.metal(16, 480, 7500, 4.2, -0.1), s.base(8, 100, 480, 12.0)
    s.hit(0.004, -5, bolt, 0.06); s.crack(0.004, -6, 0.4, 1500, 9000)
    t = 0.004 + s.about(0.034)
    s.hit(t, 0, bolt, 0.07); s.crack(t, -2, 0.5, 1200, 9000, -14); s.hit(t, -18, wall, 1.0)
    s.hit(t + s.about(0.0110), -9, bolt, 0.1)
    return s


@click("strike", 3, -24)           # electric lock of the cockpit door
def strike(name):
    s = Take(name, 0.28)
    bolt, wall = s.metal(18, 420, 7800, 5.0, -0.05), s.base(8, 95, 420, 15.0)
    s.hit(0.004, 0, bolt, 0.05); s.crack(0.004, -1, 0.45, 1500, 10000, -14); s.hit(0.004, -19, wall, 0.9)
    t = 0.004 + s.about(0.0090)
    s.hit(t, -5, bolt)
    s.hit(t + s.about(0.0250), -15, bolt, 0.1)
    return s


@click("solenoid", 3, -31)         # locks the side stick when an autopilot takes over
def solenoid(name):
    s = Take(name, 0.20)
    core, wall = s.metal(13, 260, 4200, 4.0, -0.2), s.base(7, 110, 420, 10.5)
    s.hit(0.004, 0, core, 0.12); s.hit(0.004, -19, wall, 1.0); s.crack(0.004, -7, 0.4, 1000, 6000)
    s.hit(0.004 + s.about(0.0085), -8, core, 0.2)
    return s


@click("contactor", 5, -33, rate=RATE // 2)   # one to three contactors in the bay below, through the floor
def contactor(name):
    s = Take(name, 0.42)
    box, floor = s.metal(14, 95, 1500, 9.0, -0.5), s.base(7, 60, 240, 20.0)
    t = 0.006
    for i in range(s.rng.randint(1, 4)):
        db = -4.0 * i - s.rng.uniform(0.0, 2.0)
        s.hit(t, db, box, 0.6); s.hit(t, db - 8, floor, 2.0); s.crack(t, db - 10, 1.0, 300, 4000, -12)
        s.hit(t + s.about(0.007), db - 8, box, 0.8)
        t += s.rng.uniform(0.045, 0.13)
    s.x = low(s.x, 1700)
    return s


@click("gear_lock", 3, -21, rate=RATE // 2)   # a leg of the landing gear comes home: tons against the frame, then its lock
def gear_lock(name):
    s = Take(name, 0.95)
    leg, frame, lock = s.metal(16, 60, 900, 26.0, -0.5, damp=0.45), s.base(9, 32, 130, 85.0), s.metal(14, 240, 3200, 6.0, -0.3)
    s.hit(0.006, 0, leg, 3.0); s.hit(0.006, 2, frame, 7.0); s.crack(0.006, -10, 3.0, 120, 2500, -12)
    t = s.about(0.075)
    s.hit(t, -8, leg, 3.0); s.hit(t, -7, frame, 7.0)
    t = s.about(0.230)
    s.hit(t, -6, lock, 0.3); s.crack(t, -12, 1.0, 300, 5000, -12); s.hit(t, -12, leg, 2.0)
    s.x = low(s.x, 1400)
    return s


@click("door_shut", 3, -22, rate=RATE // 2)   # a cabin door in its frame, then the bolts
def door_shut(name):
    s = Take(name, 0.70)
    door, frame, bolt = s.metal(16, 110, 2200, 12.0, -0.4, damp=0.5), s.base(8, 48, 210, 42.0), s.metal(16, 420, 6500, 4.5, -0.1)
    s.hit(0.005, 0, door, 1.2); s.hit(0.005, -3, frame, 4.0); s.crack(0.005, -9, 1.5, 300, 5000, -12)
    t = s.about(0.032)
    s.hit(t, -9, door, 1.2)
    t = s.about(0.210, 0.1)
    s.hit(t, -4, bolt, 0.1); s.crack(t, -8, 0.5, 1200, 8000, -12); s.hit(t, -11, door, 1.0)
    s.hit(t + s.about(0.026), -10, bolt, 0.12)
    return s


@click("wiper", 4, -33)            # one stroke of the blade: rubber on the glass, slow at both ends, and the crank turning round
def wiper(name):
    s = Take(name, 0.44)
    arm, frame = s.metal(12, 240, 2600, 4.5, -0.3), s.base(7, 70, 300, 14.0)
    n = int(0.40 * RATE)
    way = np.sin(np.pi * np.arange(n) / n) ** 1.6
    y = high(low(s.rng.standard_normal(n), 2600), 260, 2)
    judder = low(s.rng.standard_normal(n), 90, 2)
    y *= way * (1.0 + 0.5 * judder / np.abs(judder).max())
    hum = sum(gain(db) * np.sin(2 * np.pi * hz * np.arange(n) / RATE + s.rng.uniform(0, 6.28)) for hz, db in ((118, 0), (236, -4), (472, -12)))
    s.put(0.0, 0.16 * y / np.sqrt((y ** 2).mean()) + 0.035 * hum * np.sqrt(way))
    s.hit(0.395, -14, arm, 0.4); s.hit(0.395, -16, frame, 2.0)
    return s


def struck(s, t, hz, db, fall, overtones=((1.0, 0, 1.0), (2.0, -14, 0.55), (3.01, -22, 0.35), (4.17, -30, 0.2))):
    """a chime's tone: soft start, the overtones die first"""
    n = s.n - int(t * RATE)
    at = np.arange(n) / RATE
    s.put(t, np.minimum(at / 0.003, 1.0) * sum(
        gain(db + part) * np.exp(-6.9 * at / (fall * share)) * np.sin(2 * np.pi * hz * times * at) for times, part, share in overtones))


@click("cabin_call", 1, -27)       # hi-lo in the cabin, heard at its door
def cabin_call(name):
    s = Take(name, 2.2)
    struck(s, 0.004, 622.0, 0, 1.5)
    struck(s, 0.62, 523.0, 0, 1.6)
    return s


@click("emergency_call", 1, -24)   # three times
def emergency_call(name):
    s = Take(name, 4.2)
    for k in range(3):
        struck(s, 0.004 + 1.25 * k, 622.0, 0, 1.0)
        struck(s, 0.45 + 1.25 * k, 523.0, 0, 1.1)
    return s


@click("elec_press", 2, -26)       # the ELEC panel's button and covers: read by a380x_elec_panel.inc, loud as they are
def elec_press(name):
    return push_in(name)


@click("elec_release", 2, -30)
def elec_release(name):
    return push_out(name)


@click("elec_guard_open", 1, -28)
def elec_guard_open(name):
    return guard_open(name)


@click("elec_guard_close", 1, -26)
def elec_guard_close(name):
    return guard_shut(name)


@click("seatbelt_chime", 1, -21, room=False, rate=RATE // 2)   # SEAT BELTS going on: one low chime (a380x_chime.h makes the same)
def seatbelt_chime(name):
    s = Take(name, 2.0)
    struck(s, 0.0, 494.0, 0, 1.9)
    return s


# ---------------------------------------------------------------------------------------------- running sounds
class Loop:
    def __init__(self, name, seconds, rate):
        self.rng = dice(name)
        self.rate = rate
        self.n = int(seconds * rate) // 2 * 2
        self.step = rate / self.n
        self.lines = np.zeros(self.n // 2 + 1, complex)

    def noise(self, *points):
        """(Hz, dB per third of an octave), straight in between"""
        hz = np.arange(len(self.lines)) * self.step
        at, db = np.array(points, float).T
        inside = (hz >= at[0]) & (hz <= at[-1])
        f = hz[inside]
        amp = np.sqrt(10 ** (np.interp(np.log(f), np.log(at), db) / 10) * self.step / (0.2316 * f))
        self.lines[inside] += amp * (self.rng.standard_normal(len(f)) + 1j * self.rng.standard_normal(len(f))) / 2

    def tone(self, hz, db, wander=0.004, steady=0.4):
        """A machine's tone. No machine holds one: `steady` of its power stands still, the rest wavers around it by `wander` of its pitch."""
        middle, width = int(round(hz / self.step)), max(1.0, hz * wander / self.step)
        k = np.arange(-int(3 * width) - 1, int(3 * width) + 2)
        shape = np.exp(-0.5 * (k / width) ** 2)
        amp = gain(db) * math.sqrt((1.0 - steady) / (shape ** 2).sum() / 2.0) * shape
        lines = amp * (self.rng.standard_normal(len(k)) + 1j * self.rng.standard_normal(len(k)))
        there = (middle + k > 0) & (middle + k < len(self.lines) - 1)
        self.lines[(middle + k)[there]] += lines[there]
        self.lines[middle] += gain(db) * math.sqrt(steady) * np.exp(2j * np.pi * self.rng.uniform())

    def wave(self, swell):
        x = np.fft.irfft(self.lines, self.n) * self.n / 2
        for k in (3, 5, 8, 11):
            x = x * (1.0 + swell * np.sin(2 * np.pi * (k * np.arange(self.n) / self.n + self.rng.uniform())))
        return x

    def grains(self, x, body, rate, db):
        """`rate` small knocks a second, anywhere in the loop"""
        count = int(rate * self.n / self.rate)
        knocks = np.zeros(self.n)
        np.add.at(knocks, self.rng.randint(0, self.n, count), np.exp(0.8 * self.rng.standard_normal(count)) * self.rng.choice((-1, 1), count))
        y = np.fft.irfft(np.fft.rfft(knocks) * np.fft.rfft(body.ringing(self.n, body.amp, self.rate)), self.n)
        return x + gain(db) * y / np.sqrt((y ** 2).mean())


@loop("fans", 7.0, 16000, -45)     # the fans that cool the avionics, behind and below the pilots
def fans(s):
    s.noise((40, -16), (70, -8), (125, -3), (200, 0), (315, -3), (500, -6), (800, -9), (1250, -13), (2000, -18), (3150, -25), (6000, -38))
    for hz, db in ((97, -13), (194, -17), (388, -19)):
        s.tone(hz, db, 0.006)
    for hz in (1021, 1046, 1067):
        s.tone(hz, -21, 0.003, 0.5)
        s.tone(2 * hz, -32, 0.003)
    return s.wave(0.03)


@loop("outlets", 6.0, 16000, -42)  # air of the packs at the pilots' outlets
def outlets(s):
    s.noise((60, -12), (125, -4), (250, 0), (500, -1), (1000, -4), (2000, -8), (4000, -14), (7800, -26))
    return s.wave(0.05)


@loop("packs", 6.0, 24000, -27)    # the packs under the belly: their hot air and the turning machine
def packs(s):
    s.noise((40, -12), (80, -5), (160, 0), (315, -1), (630, -3), (1250, -4), (2500, -5), (5000, -8), (11500, -16))
    for hz, db in ((702, -14), (1404, -20), (2106, -25)):
        s.tone(hz, db, 0.003, 0.5)
    return s.wave(0.06)


@loop("pump", 3.0, 16000, -36)     # electric hydraulic pump: 8000 rpm, nine pistons, fed with 400 Hz
def pump(s):
    for times, db in ((1, -16), (2, -20), (3, -18), (6, -21), (9, 0), (18, -9), (27, -13), (36, -19), (45, -24)):
        s.tone(400.0 / 3.0 * times, db, 0.0012, 0.75)
    s.tone(400, -17, 0.0005, 0.95)
    s.tone(800, -20, 0.0005, 0.95)
    s.noise((150, -26), (400, -16), (1000, -12), (2500, -13), (5000, -18), (7800, -27))
    return s.wave(0.02)


@loop("flaps", 4.0, 16000, -37)    # the drive of the flaps: hydraulic motors, shafts and gears along the wing
def flaps(s):
    for times, db in ((1, -9), (2, 0), (3, -8), (4, -6), (6, -14), (8, -18)):
        s.tone(236.0 * times, db, 0.004, 0.35)
    s.tone(74, -9, 0.02, 0.2)
    s.noise((60, -14), (150, -7), (400, -7), (1000, -10), (2500, -17), (6000, -28))
    return s.wave(0.05)


@loop("gear_air", 8.0, 16000, -31)   # the air at the open wells and around the legs
def gear_air(s):
    s.noise((25, -9), (50, -2), (90, 0), (160, -1), (315, -4), (630, -7), (1250, -11), (2500, -17), (6000, -30))
    return s.wave(0.10)


@loop("apu_in", 6.0, 12000, -40)   # the APU through the floor of the aft cabin
def apu_in(s):
    s.noise((30, -14), (60, -6), (110, 0), (200, -2), (400, -6), (800, -12), (1600, -20), (4000, -34))
    for hz, db in ((100, -9), (200, -11), (400, -8), (800, -16)):
        s.tone(hz, db, 0.002, 0.6)
    return s.wave(0.05)


@loop("apu_out", 8.0, 24000, -21)  # its exhaust in the tail cone, with a little of its whine
def apu_out(s):
    s.noise((30, -14), (63, -5), (125, 0), (250, 0), (500, -2), (1000, -5), (2000, -8), (4000, -11), (8000, -16), (11500, -22))
    for hz, db in ((400, -14), (1130, -19), (3390, -21), (6780, -27)):
        s.tone(hz, db, 0.003, 0.3)
    return s.wave(0.07)


@loop("seat_motor", 2.5, 16000, -37)
def seat_motor(s):
    for times, db in ((1, -7), (2, -3), (3, -6), (4, -8), (6, -10), (12, -9), (24, -15)):
        s.tone(91.0 * times, db, 0.012, 0.15)
    s.noise((60, -16), (200, -10), (600, -8), (1500, -9), (3500, -13), (7500, -24))
    return s.grains(s.wave(0.06), Body(s.rng, 10, 700, 5000, 1.6), 180, -14)


@loop("slide", 2.5, 24000, -36)    # window and tables on their rails
def slide(s):
    s.noise((60, -16), (150, -8), (400, -5), (900, -6), (2000, -10), (5000, -18), (11000, -30))
    return s.grains(s.wave(0.18), Body(s.rng, 14, 260, 5200, 2.4, -0.4), 420, 0)


@loop("evacuation_horn", 0.6, 16000, -26)   # beeps: 0.3 s on, 0.3 s off
def evacuation_horn(s):
    t = np.arange(s.n) / s.rate
    x = sum(gain(db) * np.sin(2 * np.pi * round(hz * 0.6) / 0.6 * t) for hz, db in ((2900, 0), (2915, -3), (5800, -14)))
    return x * np.clip(np.minimum(t / 0.006, (0.3 - t) / 0.012), 0.0, 1.0)


@loop("ground_horn", 1.0, 16000, -23)       # calls the mechanic, in the nose gear well
def ground_horn(s):
    t = np.arange(s.n) / s.rate
    return sum(gain(-3.0 * k - (4 if k % 2 else 0)) * np.sin(2 * np.pi * k * hz * t + k) for hz in (418, 422) for k in range(1, 12))


# ---------------------------------------------------------------------------------------------- when they play
# The text of the pack (docs/FBW_SOUNDS.md has the format). PLAY <sound> <reach> [<dB> [<cents> [<in> <out> <ext>]]] becomes one
# LAYER with its ATT for every take. Places: metres from the centre of gravity, x right, y up, z aft.
REACH = {   # how a sound gets softer with the distance: (metres, what is missing to full gain)
    "hand": ((0.0, 0.0), (0.7, 0.0), (1.4, -0.35), (2.8, -0.65), (5.0, -0.85), (9.0, -1.0)),
    "room": ((0.0, 0.0), (1.5, 0.0), (4.0, -0.35), (9.0, -0.7), (18.0, -0.9), (30.0, -1.0)),
    "hull": ((0.0, 0.0), (4.0, 0.0), (10.0, -0.45), (22.0, -0.76), (36.0, -0.88), (60.0, -1.0)),
    "ramp": ((0.0, 0.0), (5.0, 0.0), (10.0, -0.5), (20.0, -0.75), (40.0, -0.875), (80.0, -0.94), (160.0, -0.973), (320.0, -0.99), (700.0, -1.0)),
}
SCORE = """
SRC AC1 dref a380x/xp12/elec/bus/ac1_powered -1 1
SRC AC2 dref a380x/xp12/elec/bus/ac2_powered -1 1
SRC AC3 dref a380x/xp12/elec/bus/ac3_powered -1 1
SRC AC4 dref a380x/xp12/elec/bus/ac4_powered -1 1
SRC AC_ANY sum 1 AC1 AC2 AC3 AC4
SRC FANS lag AC_ANY 2.5
SRC KX1 dref a380x/xp12/elec/contactor/990XU1 -1 1
SRC KX2 dref a380x/xp12/elec/contactor/990XU2 -1 1
SRC KX3 dref a380x/xp12/elec/contactor/990XU3 -1 1
SRC KX4 dref a380x/xp12/elec/contactor/990XU4 -1 1
SRC KG1 dref a380x/xp12/elec/contactor/990XG1 -1 1
SRC KG2 dref a380x/xp12/elec/contactor/990XG2 -1 1
SRC KG3 dref a380x/xp12/elec/contactor/990XG3 -1 1
SRC KG4 dref a380x/xp12/elec/contactor/990XG4 -1 1
SRC KB1 dref a380x/xp12/elec/contactor/6PB3 -1 1
SRC KA1 dref a380x/xp12/elec/contactor/10KA_5KA -1 1
SRC GENERATORS sum 1 KX1 KX2 KX3 KX4
SRC GROUND sum 1 KG1 KG2 KG3 KG4 KB1 KA1
SRC PACK1 dref a380x/xp12/air/pack_flow 0 1
SRC PACK2 dref a380x/xp12/air/pack_flow 1 1
SRC PACK3 dref a380x/xp12/air/pack_flow 2 1
SRC PACK4 dref a380x/xp12/air/pack_flow 3 1
SRC PACKS sum 1 PACK1 PACK2 PACK3 PACK4
SRC AIR lag PACKS 1.5
SRC PUMP1 dref a380x/xp12/hyd/emp_rpm 0 0.0125
SRC PUMP2 dref a380x/xp12/hyd/emp_rpm 1 0.0125
SRC PUMP3 dref a380x/xp12/hyd/emp_rpm 2 0.0125
SRC PUMP4 dref a380x/xp12/hyd/emp_rpm 3 0.0125
SRC FLAP_AT dref sim/flightmodel2/controls/flap1_deploy_ratio -1 1
SRC FLAP_D deriv FLAP_AT 0.1
SRC FLAP_RUNS abs FLAP_D 100
SRC FLAP_DRIVE lag FLAP_RUNS 0.35
SRC SLAT_AT dref sim/flightmodel2/controls/slat1_deploy_ratio -1 1
SRC SLAT_D deriv SLAT_AT 0.1
SRC SLAT_RUNS abs SLAT_D 100
SRC SLAT_DRIVE lag SLAT_RUNS 0.35
SRC LEG1 dref sim/flightmodel2/gear/deploy_ratio 0 1
SRC LEG2 dref sim/flightmodel2/gear/deploy_ratio 1 1
SRC LEG3 dref sim/flightmodel2/gear/deploy_ratio 2 1
SRC LEG4 dref sim/flightmodel2/gear/deploy_ratio 3 1
SRC LEG5 dref sim/flightmodel2/gear/deploy_ratio 4 1
SRC LEGS sum 0.2 LEG1 LEG2 LEG3 LEG4 LEG5
SRC LEGS_D deriv LEGS 0.4
SRC LEGS_MOVE abs LEGS_D 1
SRC IAS dref sim/flightmodel/position/indicated_airspeed -1 1
SRC APU dref a380x/xp12/apu/n_percent -1 1
SRC OUTSIDE setting exterior_volume 0
SRC SEAT_L1 dref a380x/xp12/cockpit/captain_seat_fwd_aft -1 1
SRC SEAT_L2 dref a380x/xp12/cockpit/captain_seat_height -1 1
SRC SEAT_R1 dref a380x/xp12/cockpit/first_officer_seat_fwd_aft -1 1
SRC SEAT_R2 dref a380x/xp12/cockpit/first_officer_seat_height -1 1
SRC SEAT_L sum 1 SEAT_L1 SEAT_L2
SRC SEAT_R sum 1 SEAT_R1 SEAT_R2
SRC SEAT_LD deriv SEAT_L 0.1
SRC SEAT_RD deriv SEAT_R 0.1
SRC SEAT_LM abs SEAT_LD 1
SRC SEAT_RM abs SEAT_RD 1
SRC WINDOW_L dref a380x/xp12/cockpit/captain_sliding_window -1 1
SRC WINDOW_R dref a380x/xp12/cockpit/first_officer_sliding_window -1 1
SRC WINDOW_LD deriv WINDOW_L 0.05
SRC WINDOW_RD deriv WINDOW_R 0.05
SRC WINDOW_LM abs WINDOW_LD 1
SRC WINDOW_RM abs WINDOW_RD 1
SRC TABLE_L dref a380x/xp12/cockpit/captain_table -1 1
SRC TABLE_R dref a380x/xp12/cockpit/first_officer_table -1 1
SRC TABLE_LD deriv TABLE_L 0.05
SRC TABLE_RD deriv TABLE_R 0.05
SRC TABLE_LM abs TABLE_LD 1
SRC TABLE_RM abs TABLE_RD 1
SRC CALL_MECH dref a380x/xp12/cockpit/calls_mech_pressed -1 1
SRC CALL1 dref a380x/xp12/cockpit/calls_all_pressed -1 1
SRC CALL2 dref a380x/xp12/cockpit/calls_main_deck_pressed -1 1
SRC CALL3 dref a380x/xp12/cockpit/calls_upper_deck_pressed -1 1
SRC CALL4 dref a380x/xp12/cockpit/calls_purs_pressed -1 1
SRC CALL5 dref a380x/xp12/cockpit/calls_rest_main_pressed -1 1
SRC CALL6 dref a380x/xp12/cockpit/calls_rest_fwd_pressed -1 1
SRC CALL sum 1 CALL1 CALL2 CALL3 CALL4 CALL5 CALL6
SRC CALL_EMER dref a380x/xp12/ovhd/pb/calls_emer -1 1
SRC EVAC dref a380x/xp12/cockpit/evac_horn -1 1
SRC FLAP_LEVER dref sim/cockpit2/controls/flap_handle_request_ratio -1 1
SRC AP1 dref a380x/xp12/fcu/ap1_active -1 1
SRC AP2 dref a380x/xp12/fcu/ap2_active -1 1
SRC AP sum 1 AP1 AP2

EVENT flap_lever enter cockpit_controls
EMIT 0.135 1.478 -27.287
COND FLAP_LEVER det 5 0 0.25 0.5 0.75 1
PLAY flap_lever hand
END
EVENT gear_lever control cockpit_controls
PLAY gear_lever hand
CTRL change dref a380x/xp12/center_right/gear_lever -1 -0.687 1.311 -28.153
END
EVENT park_brake control cockpit_controls
PLAY park_brake hand
CTRL change dref sim/cockpit2/controls/parking_brake_ratio -1 -0.181 1.541 -27.160
END
EVENT stick_lock enter cockpit_controls
EMIT -0.851 1.745 -27.693
COND AP ge 0.5
PLAY solenoid hand
END
EVENT stick_free enter cockpit_controls
EMIT -0.851 1.745 -27.693
COND AP lt 0.5
PLAY solenoid hand -3
END

EVENT fans while systems
EMIT 0 1.980 -25.330
COND FANS ge 0.02
PLAY fans room
CURVE FANS vol 3 0 -1 0 0.5 -0.6 0 1 0 0
CURVE FANS pitch 2 0 -1000 0 1 0 0
END
EVENT outlets while systems
EMIT 0 2.200 -28.000
COND AIR ge 0.01
PLAY outlets room
CURVE AIR vol 5 0 -1 0 0.3 -0.65 0 1 -0.25 0 1.8 0 0 3 0.4 0
END
EVENT cabin_air while systems
EMIT 0 1.500 -2.000
COND AIR ge 0.01
PLAY outlets hull -3 -250
CURVE AIR vol 5 0 -1 0 0.3 -0.65 0 1 -0.25 0 1.8 0 0 3 0.4 0
END
EVENT packs_outside while systems
EMIT 0 -2.450 -17.400
COND AIR ge 0.01
PLAY packs ramp 0 0 0 1 1
CURVE AIR vol 5 0 -1 0 0.3 -0.7 0 1 -0.3 0 1.8 0 0 3 0.4 0
CURVE OUTSIDE vol 3 -50 -0.75 0 0 0 0 50 0.6 0
END
EVENT contactor enter systems
EMIT -0.119 0.600 -26.900
COND GENERATORS chg
PLAY contactor room
END
EVENT contactor_ground enter systems
EMIT 0.300 0.600 -26.500
COND GROUND chg
PLAY contactor room
END
"""
for number, x in ((1, -4.2), (2, -4.6), (3, 4.2), (4, 4.6)):
    SCORE += f"""
EVENT pump{number} while systems
EMIT {x} -3.900 3.000
COND PUMP{number} ge 4
PLAY pump hull 0 {(number * 7) % 11 - 5} 1 0 0
CURVE PUMP{number} vol 3 0 -1 0 50 -0.6 0 100 0 0
CURVE PUMP{number} pitch 3 0 -3600 0 50 -1200 0 100 0 0
PLAY pump ramp 5 {(number * 7) % 11 - 5} 0 1 1
CURVE PUMP{number} vol 3 0 -1 0 50 -0.6 0 100 0 0
CURVE PUMP{number} pitch 3 0 -3600 0 50 -1200 0 100 0 0
CURVE OUTSIDE vol 3 -50 -0.75 0 0 0 0 50 0.6 0
END"""
for part, z, cents in (("FLAP", 6.0, 0), ("SLAT", -6.5, 330)):
    SCORE += f"""
EVENT {part.lower()}s_run while systems
EMIT 0 -1.200 {z}
COND {part}_DRIVE ge 0.15
PLAY flaps hull 0 {cents} 1 0 0
CURVE {part}_DRIVE vol 3 0 -1 0 1.2 -0.3 0 2.5 0 0
CURVE {part}_DRIVE pitch 3 0 -1900 0 1.2 -500 0 3 0 0
PLAY flaps ramp 3 {cents} 0 1 1
CURVE {part}_DRIVE vol 3 0 -1 0 1.2 -0.3 0 2.5 0 0
CURVE {part}_DRIVE pitch 3 0 -1900 0 1.2 -500 0 3 0 0
CURVE OUTSIDE vol 3 -50 -0.75 0 0 0 0 50 0.6 0
END"""
SCORE += """
EVENT gear_air while systems
EMIT 0 -1.600 -25.800
COND LEGS ge 0.02
COND IAS ge 70
PLAY gear_air room 0 0 1 0 0
CURVE IAS vol 5 70 -1 0 110 -0.86 0 160 -0.6 0 200 -0.35 0 250 0 0
CURVE LEGS vol 3 0 -1 0 0.15 -0.25 0 1 -0.25 0
CURVE LEGS_MOVE vol 2 0 -0.35 0 0.03 0 0
CURVE IAS pitch 2 70 -400 0 250 200 0
END
EVENT gear_lock control systems
PLAY gear_lock hull
CTRL top dref sim/flightmodel2/gear/deploy_ratio 0 0 -3.000 -24.500
CTRL bottom dref sim/flightmodel2/gear/deploy_ratio 0 0 -3.000 -24.500
CTRL top dref sim/flightmodel2/gear/deploy_ratio 1 -5.800 -3.500 -0.500
CTRL bottom dref sim/flightmodel2/gear/deploy_ratio 1 -5.800 -3.500 -0.500
CTRL top dref sim/flightmodel2/gear/deploy_ratio 2 5.800 -3.500 -0.500
CTRL bottom dref sim/flightmodel2/gear/deploy_ratio 2 5.800 -3.500 -0.500
CTRL top dref sim/flightmodel2/gear/deploy_ratio 3 -2.600 -3.800 3.000
CTRL bottom dref sim/flightmodel2/gear/deploy_ratio 3 -2.600 -3.800 3.000
CTRL top dref sim/flightmodel2/gear/deploy_ratio 4 2.600 -3.800 3.000
CTRL bottom dref sim/flightmodel2/gear/deploy_ratio 4 2.600 -3.800 3.000
END
EVENT gear_unlock control systems
PLAY gear_lock hull -9 300
CTRL rise dref sim/flightmodel2/gear/deploy_ratio 0 0 -3.000 -24.500
CTRL fall dref sim/flightmodel2/gear/deploy_ratio 0 0 -3.000 -24.500
END
EVENT apu_inside while apu
EMIT 0 3.300 34.000
COND APU ge 3
PLAY apu_in hull 0 0 1 0 0
CURVE APU vol 4 3 -1 0 20 -0.75 0 60 -0.35 0 95 0 0
CURVE APU pitch 4 3 -3000 0 25 -1700 0 60 -700 0 100 0 0
END
EVENT apu_outside while apu
EMIT 0 3.350 40.150
COND APU ge 3
PLAY apu_out ramp 0 0 0 1 1
CURVE APU vol 5 3 -1 0 20 -0.85 0 50 -0.6 0 90 -0.1 0 100 0 0
CURVE APU pitch 4 3 -2600 0 25 -1500 0 60 -650 0 100 0 0
CURVE OUTSIDE vol 3 -50 -0.75 0 0 0 0 50 0.6 0
END
EVENT wiper control systems
PLAY wiper room
CTRL rise dref a380x/xp12/wipers/captain_sweep -1 -0.350 1.970 -28.450
CTRL fall dref a380x/xp12/wipers/captain_sweep -1 -0.350 1.970 -28.450
CTRL rise dref a380x/xp12/wipers/first_officer_sweep -1 0.350 1.970 -28.450
CTRL fall dref a380x/xp12/wipers/first_officer_sweep -1 0.350 1.970 -28.450
END
EVENT cockpit_door_lock control systems
PLAY strike room
CTRL change dref a380x/xp12/cockpit_door/locked -1 0 1.980 -25.700
END
EVENT cockpit_door_opens control systems
PLAY latch room
CTRL rise dref sim/flightmodel2/misc/door_open_ratio 16 -0.381 1.900 -25.870
END
EVENT cockpit_door_shuts control systems
PLAY door_shut room -4 300
CTRL bottom dref sim/flightmodel2/misc/door_open_ratio 16 -0.381 1.900 -25.870
END
EVENT cabin_call enter systems
EMIT 0 1.980 -25.330
COND CALL ge 0.5
COND AC_ANY ge 0.5
PLAY cabin_call room
END
EVENT emergency_call enter systems
EMIT 0 1.980 -25.330
COND CALL_EMER ge 0.5
COND AC_ANY ge 0.5
PLAY emergency_call room
END
EVENT ground_horn while systems
EMIT 0 -3.200 -23.000
COND CALL_MECH ge 0.5
PLAY ground_horn hull -14 0 1 0 0
PLAY ground_horn ramp 0 0 0 1 1
CURVE OUTSIDE vol 3 -50 -0.75 0 0 0 0 50 0.6 0
END
EVENT evacuation_horn while systems
EMIT 0 2.300 -27.000
COND EVAC ge 0.5
PLAY evacuation_horn room
END
"""
for side, x in (("L", -1), ("R", 1)):
    SCORE += f"""
EVENT seat_{side} while cockpit_controls
EMIT {0.597 * x:.3f} 1.250 -27.000
COND SEAT_{side}M ge 0.01
PLAY seat_motor hand
END
EVENT slide_window_{side} while cockpit_controls
EMIT {1.142 * x:.3f} 1.882 -27.578
COND WINDOW_{side}M ge 0.04
PLAY slide hand 2 -200
END
EVENT slide_table_{side} while cockpit_controls
EMIT {0.530 * x:.3f} 1.663 -27.931
COND TABLE_{side}M ge 0.04
PLAY slide hand -6 150
END"""

# What a kind of control sounds like: event, and what sets it off. A command is pressed and let go; a value changes at once, or takes
# its time: it starts to rise or fall, and arrives at the top or the bottom.
KINDS = {
    "push": (("push_in", "press change"), ("push_out", "release")),   # change: APU MASTER, a value and no command
    "small": (("small_in", "press"), ("small_out", "release")),
    "key": (("key", "press"),),
    "tick": (("tick", "press"),),
    "detent": (("detent", "change press"),),
    "selector": (("selector", "change press"),),
    "switch": (("switch", "change press"),),
    "master": (("master", "change"),),
    "knob_push": (("knob_push", "press"),),
    "knob_pull": (("knob_pull", "press"),),
    "guard": (("guard_move", "rise"), ("guard_move", "fall"), ("guard_open", "top"), ("guard_shut", "bottom")),
    "cover": (("guard_open", "rise"), ("guard_shut", "fall")),
    "breaker": (("breaker_out", "rise"), ("breaker_in", "fall")),
    "fire_push": (("latch", "rise"), ("breaker_in", "fall")),
    "handle": (("handle", "rise"), ("handle", "fall")),
    "furniture": (("handle", "rise"), ("handle", "fall"), ("soft_stop", "top"), ("soft_stop", "bottom")),
    "window": (("latch", "rise"), ("latch", "bottom"), ("soft_stop", "top")),
    "compartment": (("latch", "rise"), ("latch", "bottom")),
    "cabin_door": (("latch", "rise"), ("door_shut", "bottom")),
}
SOUND_REACH = {"cabin_door": "room"}   # else within reach of a hand


# ---------------------------------------------------------------------------------------------- measuring and writing
def ear(x, rate):
    """A-weighting (IEC 61672)"""
    def weight(f):
        f2 = np.maximum(f, 1e-3) ** 2
        return 1.2589 * (12194.0 ** 2 * f2 * f2) / ((f2 + 20.6 ** 2) * np.sqrt((f2 + 107.7 ** 2) * (f2 + 737.9 ** 2)) * (f2 + 12194.0 ** 2))
    return np.fft.irfft(np.fft.rfft(x, 2 * len(x)) * weight(np.fft.rfftfreq(2 * len(x), 1.0 / rate)), 2 * len(x))[:len(x)]


def db_of(x):
    return 20.0 * math.log10(max(float(x), 1e-9))


def loudest(x, rate):
    n = int(0.035 * rate)
    power = np.concatenate(([0.0], np.cumsum(ear(x, rate) ** 2)))
    return db_of(math.sqrt((power[n:] - power[:-n]).max() / n))


def halved(x):
    """Half the sample rate. The filter works in both directions: a click must not be preceded by its own echo, so it is a gentle one."""
    keep = np.fft.rfft(x, len(x) // 2 * 2)
    f = np.arange(len(keep)) / (len(keep) - 1)
    return np.fft.irfft((keep * np.clip((0.5 - f) / 0.1, 0.0, 1.0))[:len(keep) // 2 + 1], len(keep) // 2 * 2) / 2.0


def click_takes(name):
    """-> [(samples -1..1, rate, dB to play them at)]"""
    make, takes, loud, room, rate = CLICKS[name]
    done = []
    for number in range(takes):
        s = make(f"{name} {number}")
        x = in_the_flight_deck(s.x) if room else s.x
        fade = int(0.02 * RATE)
        x[-fade:] *= 0.5 + 0.5 * np.cos(np.pi * (np.arange(fade) + 1) / fade)
        if rate != RATE:
            x = halved(x)
        x *= gain(loud - loudest(x, rate))
        x = np.where(np.abs(x) > 0.5, np.sign(x) * (0.5 + 0.39 * np.tanh((np.abs(x) - 0.5) / 0.39)), x)   # a peak too short to hear, under -1 dB
        top = np.abs(x).max()
        done.append((x * 0.94 / top, rate, db_of(top / 0.94)))
    return done


def loop_take(name):
    make, seconds, rate, loud = LOOPS[name]
    x = make(Loop(name, seconds, rate))
    x = x * 0.94 / np.abs(x).max()
    spectrum = np.fft.rfft(x)   # without padding: the loop goes round
    f2 = np.maximum(np.fft.rfftfreq(len(x), 1.0 / rate), 1e-3) ** 2
    weight = 1.2589 * (12194.0 ** 2 * f2 * f2) / ((f2 + 20.6 ** 2) * np.sqrt((f2 + 107.7 ** 2) * (f2 + 737.9 ** 2)) * (f2 + 12194.0 ** 2))
    return x, rate, loud - db_of(np.sqrt((np.fft.irfft(spectrum * weight, len(x)) ** 2).mean()))


def pcm(x) -> bytes:
    return np.rint(x * 32767.0).astype("<i2").tobytes()


def wav(x, rate) -> bytes:
    data = pcm(x)
    return (b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 1, 1, rate, 2 * rate, 2, 16)
            + b"data" + struct.pack("<I", len(data)) + data)


def controls():
    """-> [(kind, fill, "cmd" or "dref", name, index, "x y z")]"""
    rows = []
    for line in CONTROLS.read_text(encoding="utf-8").splitlines():
        w = line.split()
        if w and w[0] != "#":
            rows.append((w[0], w[1] == "fill", w[2], w[3], int(w[4]), " ".join(w[5:8])))
    return rows


def score() -> str:
    text = SCORE
    table = controls()
    for fill in (False, True):
        for kind, sounds in KINDS.items():
            for sound in dict.fromkeys(name for name, _ in sounds):
                rows = []
                for of, filled, how, name, index, place in table:
                    if of != kind or filled != fill:
                        continue
                    for edge in (e for s, edges in sounds if s == sound for e in edges.split()):
                        if (edge in ("press", "release")) == (how == "cmd"):
                            rows.append(f"CTRL {edge} {how} {name} {'' if how == 'cmd' else f'{index} '}{place}")
                if rows:
                    text += "\n".join((f"\nEVENT {kind}_{sound}{'_fill' if fill else ''} control cockpit_controls", *(("FILL",) if fill else ()),
                                       f"PLAY {sound} {SOUND_REACH.get(kind, 'hand')}", *rows, "END"))
    return text


def files() -> dict[str, bytes]:
    """path below native/avionics/sounds -> content"""
    out, clips, takes = {}, [], {}
    used = dict.fromkeys(line.split()[1] for line in score().splitlines() if line.startswith("PLAY "))
    for name in used:
        made = [loop_take(name)] if name in LOOPS else click_takes(name)
        takes[name] = []
        for number, (x, rate, db) in enumerate(made):
            file = f"clips/{name}{f'_{number + 1}' if len(made) > 1 else ''}.wav"
            out["own/" + file] = wav(x, rate)
            takes[name].append((len(clips), db))
            clips.append(f"CLIP {file} 1 {rate} {int(name in LOOPS)}")
    lines = ["A380X-FBW-SOUND 2", "# The project's own sounds, computed by tools/build_own_sounds.py (docs/OWN_SOUNDS.md). Do not edit.",
             "# SPDX-License-Identifier: GPL-3.0-or-later", *clips]
    for line in score().splitlines():
        w = line.split()
        if w and w[0] == "PLAY":
            db, cents, inside, outside, ext = (w[3:] + ["0", "0", "1", "0", "0"][len(w) - 3:])[:5]
            reach = REACH[w[2]]
            several = len(takes[w[1]]) > 1
            for clip, level in takes[w[1]]:
                lines.append(f"LAYER {clip} {level + float(db):.1f} {cents} {ext} {inside} {outside} {reach[-1][0]:g} {int(several)}")
                lines.append(f"ATT {len(reach)} " + " ".join(f"{at:g} {less:g} 0" for at, less in reach))
        elif w:
            lines.append(line)
    out["own/events.txt"] = ("\n".join(lines) + "\n").encode()
    # the ELEC panel's own player has no level of its own, so these carry theirs
    for sound, names in (("elec_press", ("elec_pb_press_a", "elec_pb_press_b")), ("elec_release", ("elec_pb_release_a", "elec_pb_release_b")),
                         ("elec_guard_open", ("elec_guard_open",)), ("elec_guard_close", ("elec_guard_close",))):
        for name, (x, _, db) in zip(names, click_takes(sound), strict=True):
            out[f"{name}.pcm"] = pcm(x * gain(db))
    x, rate, db = click_takes("seatbelt_chime")[0]
    out["cockpit/seatbelt_chime.wav"] = wav(x * gain(db), rate)
    return out


def same(a: bytes, b: bytes, text: bool) -> bool:
    """Another processor may round the last digit of a sample the other way."""
    if a == b or text or len(a) != len(b):
        return a == b
    head = 44 if a[:4] == b"RIFF" else 0
    return a[:head] == b[:head] and int(np.abs(np.frombuffer(a[head:], "<i2").astype(int) - np.frombuffer(b[head:], "<i2")).max()) <= 1


# ---------------------------------------------------------------------------------------------- the cockpit's controls
# Selectors and switches click when they turn, whoever turns them, and not at their stops: the value they set.
SETS = {
    "a380x/xp12/center_right/autobrake": "a380x/xp12/center_right/autobrake_selected",
    "a380x/xp12/center_right/antiskid": "a380x/xp12/center_right/antiskid_on",
    "a380x/xp12/clock/et": "a380x/xp12/clock/et_selector",
    "a380x/xp12/efis/captain/range": "a380x/xp12/efis/captain/range_index",
    "a380x/xp12/efis/first_officer/range": "a380x/xp12/efis/first_officer/range_index",
    "a380x/xp12/fcu/altitude_step": "a380x/xp12/fcu/altitude_selector",
    "a380x/xp12/elec/lights/strobe": "a380x/xp12/elec/lights/strobe_switch",
    "a380x/xp12/elec/lights/nose": "a380x/xp12/elec/lights/nose_switch",
    "a380x/xp12/ovhd/ann_lt": "a380x/xp12/elec/ann_lt",
    "a380x/xp12/gear/grvty_switch": "a380x/xp12/gear/grvty_switch_pos",
    "a380x/xp12/cockpit_door": "a380x/xp12/cockpit_door/position",
    "sim/lights/landing_lights": "sim/cockpit2/switches/landing_lights_on",
    "sim/lights/nav_lights": "sim/cockpit2/switches/navigation_lights_on",
    "sim/lights/beacon_lights": "sim/cockpit2/switches/beacon_on",
}
SAME_NAME = re.compile(r"a380x/xp12/(clock/mode|efis/\w+/mode|adirs/ir\d_mode|switching/\w+|eng_start/selector|wipers/\w+_selector|cockpit/xbleed"
                       r"|rmp/\d/(int_rad|nav_sel|stby_nav_cover)|lighting/\w+_console_floor|oit/\w+_side"
                       r"|cockpit/(rwy_turn_off|wing_lt|logo_lt|storm_lt|emer_exit_lt|stby_compass_lt|evac_capt|elt))$")
WAY = re.compile(r"[_/](up|down|left|right|toggle|on|off|lock|unlock)$")
# Not from this list: the ELEC panel and the engine levers have players of their own, the flap lever, gear lever and parking brake
# stand in SCORE, a seat's motor is heard there, touch screens and the windows that pop up are no mechanical parts, and the shades
# and bins of the cabin are too many to be watched every frame.
SILENT = re.compile(r"a380x/xp12/(elec/(?!lights/|bat_selector)|center_right/gear|cockpit/\w+_seat_|mfd/|ewd/popup)|sim/flight_controls/park_brake"
                    r"|sim/cockpit2/engine/actuators/(throttle|flap)|\[\d+\]/|cabin/")
BY_NAME = (   # the first that fits
    (r"^sim/flight_controls/door_toggle_", "cabin_door"),
    (r"^a380x/xp12/(guard|gear/grvty_(master_)?guard)|/fire/\w+_guard", "guard"),
    (r"stby_nav_cover", "cover"),
    (r"/fire/\w+_pb$", "fire_push"),
    (r"/cb/", "breaker"),
    (r"_sliding_window$", "window"),
    (r"/cockpit/\w+_door$", "compartment"),
    (r"/cockpit/\w+(_table|_keyboard|_footrest|_armrest_stow|_armrest_fwd)$", "furniture"),
    (r"/cockpit/\w+_side_handle$", "handle"),
    (r"/fcu/\w+_push$|_knob_push$|_azim_push$|/isis2?/set_push$|baro_std$", "knob_push"),
    (r"/fcu/\w+_pull$|/baro_qnh$", "knob_pull"),
    (r"/(kccu|oit)/|/rmp/\d/|/ecam/sd/\w+$|/isis2?/|/surv/", "key"),
    (r"^a380x/xp12/(fcu|efis|glareshield|clock|center_right|thrust)/", "small"),
    (r"^a380x/xp12/trim/", "switch"),
    (r"", "push"),
)


def turned(axis, degrees):
    v = np.array(axis, float)
    v /= np.linalg.norm(v) or 1.0
    c, s = math.cos(math.radians(degrees)), math.sin(math.radians(degrees))
    m = np.eye(4)
    m[:3, :3] = c * np.eye(3) + (1 - c) * np.outer(v, v) + s * np.array(((0, -v[2], v[1]), (v[2], 0, -v[0]), (-v[1], v[0], 0)))
    return m


def moved(by):
    m = np.eye(4)
    m[:3, 3] = by
    return m


def click_areas(path: Path):
    """Every manipulator of an OBJ8 -> (its line in words, the middle of what one clicks on, metres in the cockpit, at rest)"""
    points, corners, found, now, area, axis = [], [], [], [np.eye(4)], None, None
    for line in path.open(encoding="utf-8", errors="replace"):
        w = line.split()
        if not w:
            continue
        if w[0] == "VT":
            points.append((float(w[1]), float(w[2]), float(w[3]), 1.0))
        elif w[0] == "IDX10":
            corners += map(int, w[1:11])
        elif w[0] == "IDX":
            corners.append(int(w[1]))
        elif w[0].startswith("ATTR_manip") and w[0] not in ("ATTR_manip_keyframe", "ATTR_manip_wheel"):
            area = None if w[0] == "ATTR_manip_none" else (w, [])
            if area:
                found.append(area)
        elif w[0] == "ANIM_begin":
            now.append(now[-1])
        elif w[0] == "ANIM_end":
            now.pop()
        elif w[0] == "ANIM_trans":
            now[-1] = now[-1] @ moved([float(v) for v in w[1:4]])
        elif w[0] == "ANIM_rotate":
            now[-1] = now[-1] @ turned([float(v) for v in w[1:4]], float(w[4]))
        elif w[0] in ("ANIM_trans_begin", "ANIM_rotate_begin"):
            axis = [float(v) for v in w[1:4]] if w[0] == "ANIM_rotate_begin" else None
            first = True
        elif w[0] in ("ANIM_trans_key", "ANIM_rotate_key") and first:
            now[-1] = now[-1] @ (moved([float(v) for v in w[2:5]]) if axis is None else turned(axis, float(w[2])))
            first = False
        elif w[0] == "TRIS" and area:
            some = np.array([points[i] for i in corners[int(w[1]):int(w[1]) + int(w[2])]]) @ now[-1].T
            area[1].extend((some[:, :3].min(0), some[:, :3].max(0)))
    return [(w, (np.min(box, 0) + np.max(box, 0)) / 2) for w, box in found if box]


def sort_out(words):
    """A manipulator -> [(kind, "cmd" or "dref", name, index)]"""
    kind, cursor = words[0], words[1]
    names = [w for w in words[2:] if re.match(r"(a380x|sim)/", w)]   # the rest: numbers and the words of the label
    if not names or kind in ("ATTR_manip_device", "ATTR_manip_drag_rotate") or SILENT.search(names[0]):
        return []
    name = names[0]
    value = re.fullmatch(r"(.*)\[(\d+)\]", name)
    if kind == "ATTR_manip_toggle":
        if name == "sim/cockpit2/electrical/APU_starter_switch":   # its START step belongs to another button
            return [("push", "dref", "a380x/xp12/apu/master_on", -1)]
        return [("master", "dref", value[1], int(value[2]))] if value and "mixture_ratio" in name else []
    if kind == "ATTR_manip_axis_switch_up_down":
        return [("switch", "dref", name, -1)]
    base = WAY.sub("", name)
    sets = SETS.get(base) or (base if SAME_NAME.search(base) else None)
    of = next(k for pattern, k in BY_NAME if re.search(pattern, base if kind == "ATTR_manip_command" and name.endswith("_toggle") else name))
    if of == "cabin_door":
        number = int(name.rsplit("_", 1)[1]) - 1
        return [(of, "dref", "sim/flightmodel2/misc/door_open_ratio", number)] if number < 16 else []
    if of in ("guard", "fire_push", "breaker", "window", "compartment", "furniture", "handle"):
        return [(of, "dref", re.sub(r"_toggle$", "", name), -1)]
    if of == "cover":
        return [(of, "dref", base, -1)]
    if kind == "ATTR_manip_command_knob":
        if sets:
            return [("selector" if re.search("eng_start|adirs", base) else "detent", "dref", sets, -1)]
        return [("tick", "cmd", n, -1) for n in names]
    if kind == "ATTR_manip_command_switch_up_down" or sets:
        return [("switch", "dref", sets, -1)] if sets else [("switch", "cmd", n, -1) for n in names]
    if cursor == "hand" and of == "push":
        of = "small"
    return [(of, "cmd", name, -1)]


def read_controls(aircraft: Path) -> str:
    listed = set()
    for name in ("sounds/extra/A380X-XP12.snd", "fmod/A380X-XP12.snd"):   # our own text, wherever it is
        if (aircraft / name).is_file():
            listed |= set(re.findall(r"[\w]+(?:/[\w]+)+(?:\[\d+\])?", (aircraft / name).read_text(encoding="utf-8", errors="replace")))
    if not listed:
        sys.exit("no A330 list in this aircraft (sounds/extra/A380X-XP12.snd or fmod/A380X-XP12.snd)")
    rows = {}
    for words, at in click_areas(aircraft / "objects/interior/cockpit-controls/a380x_cockpit_controls.obj"):
        for kind, how, name, index in sort_out(words):
            full = name if index < 0 else f"{name}[{index}]"
            fill = bool({full, name + "_toggle", *(w for w in words if re.match(r"(a380x|sim)/", w))} & listed)
            # the object's axes, metres -> the centre of gravity's, as in tools/fbw_switch_clicks.py
            place = f"{-at[0]:.3f} {at[1] - 0.8658:.3f} {4.8771 - at[2]:.3f}"
            rows.setdefault((how, name, index), f"{kind} {'fill' if fill else '-'} {how} {name} {index} {place}")
    return ("# The controls of the cockpit that make a sound, and where they are: tools/build_own_sounds.py --controls <aircraft>\n"
            "# kind, fill (X-Plane plays it where the A330 list is in use), command or value, its name and index, x y z in metres\n"
            + "\n".join(rows.values()) + "\n")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--check", action="store_true", help="compare, write nothing")
    parser.add_argument("--controls", type=Path, metavar="AIRCRAFT", help="write tools/own_sound_controls.txt from the cockpit object")
    parser.add_argument("--output", type=Path, default=SOUNDS)
    args = parser.parse_args()
    if args.controls:
        text = read_controls(args.controls)
        if args.check:
            print("up to date" if CONTROLS.read_text(encoding="utf-8") == text else f"{CONTROLS.name} is stale")
            return int(CONTROLS.read_text(encoding="utf-8") != text)
        CONTROLS.write_text(text, encoding="utf-8")
        print(f"{CONTROLS.name}: {len(text.splitlines()) - 2} controls")
    made = files()
    there = {p.relative_to(args.output).as_posix() for p in (args.output / "own").rglob("*") if p.is_file() and p.name != ".DS_Store"}
    left = sorted(there - set(made))
    stale = [name for name, data in made.items() if not (args.output / name).is_file()
             or not same((args.output / name).read_bytes(), data, name.endswith(".txt"))]
    if args.check:
        for name in stale + left:
            print(f"{name}: not what tools/build_own_sounds.py makes", file=sys.stderr)
        print(f"{len(made)} files, {len(stale)} stale, {len(left)} left over")
        return int(bool(stale or left))
    for name in left:
        (args.output / name).unlink()
    for name in stale:
        (args.output / name).parent.mkdir(parents=True, exist_ok=True)
        (args.output / name).write_bytes(made[name])
    print(f"{len(made)} files, {sum(map(len, made.values())) // 1024} kB, {len(stale)} written, {len(left)} removed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
