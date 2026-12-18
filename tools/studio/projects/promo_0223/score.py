import collections
import math
import random
import subprocess

import mido
import numpy as np

from tools.studio.audio import R

BEAT = 28800
T = BEAT * 200
rng = random.Random(471809)
pp = 960
channels = {
    "silk": (107, 57),
    "reed": (74, 67),
    "xiao": (77, 72),
    "echo": (108, 76),
    "harp": (46, 51),
    "pluck": (45, 48),
    "cello": (42, 73),
    "bass": (32, 64),
    "veil": (49, 63),
    "bow": (48, 55),
    "brass": (60, 75),
    "drum": (47, 64),
    "pipa": (25, 82),
    "bell": (10, 61),
}
events = collections.defaultdict(list)


def clamp(v, a=1, b=126):
    return int(max(a, min(b, round(v))))


def say(inst, t, cmd, **kw):
    events[inst].append((max(0, round(t * pp)), mido.Message(cmd, time=0, **kw)))


def note(k, t, p, d, v, j=0):
    if j:
        t += rng.uniform(-j, j)
        v += rng.uniform(-4, 4)
    if k in ("bass", "cello", "brass"):
        v = max(84, min(115, 84 + (v - 43) * 0.52))
    say(k, t, "note_on", note=p, velocity=clamp(v))
    say(k, t + d, "note_off", note=p, velocity=0)


def ctl(inst, t, cc, v):
    say(inst, t, "control_change", control=cc, value=clamp(v, 0, 127))


def pitch(k, t, amount):
    say(k, t, "pitchwheel", pitch=clamp(amount * 4096, -8192, 8191))


def gesture(k, t, d, velocity, flutter=True):
    # Slightly varied attacks, breath and pitch relaxation on the two solo winds.
    steps = max(4, round(d * 30))
    vibrato = rng.uniform(4.4, 5.55) * 0.60
    depth = rng.uniform(0.043, 0.109)
    up = rng.uniform(0.075, 0.23)
    tail = rng.uniform(0.035, 0.162)
    for m in range(steps):
        u = m / steps
        sec = u * d
        end = (1 - u) * d
        ctl(
            k,
            t + sec,
            11,
            111 - 23 * math.exp(-sec * 17) + 7 * math.sin(u * math.pi) - 26 * math.exp(-end * 7.8),
        )
        bend = -up * math.exp(-sec * 18) - tail * math.exp(-end * 10)
        if flutter:
            bend += math.sin((sec - 0.10) * math.tau * vibrato) * depth * min(1, max(0, sec - 0.14) * 2.1)
        pitch(k, t + sec, bend)


def wind(k, t, n, d, v, slide=False):
    if slide:
        pitch(k, t - 0.103, -0.08)
        note(k, t - 0.10, n - 2, 0.093, 0.69 * v)
    note(k, t, n, d * 0.979, v)
    gesture(k, t, d * 0.974, v)


def strum(t, nn, v=70, size=0.38, k="silk"):
    for i, n in enumerate(nn):
        start = t + size * (i / len(nn)) ** 0.78
        note(k, start, n, 1.4 - i * 0.055, v - abs(i - len(nn) * 0.65) * 5, 0.003)


def trem(k, t, n, d, v, speed=0.101):
    for dt in np.arange(0, d - 0.003, speed):
        note(k, t + dt, n, speed * 0.87, v * (0.80 + 0.19 * math.sin(dt / d * math.pi)), 0.003)


def sequence(k, bar, motif, voicing=0, vel=72):
    for at, d, p, *mods in motif:
        tm = bar * 4 + at
        bright = mods[0] if mods else 0
        ornament = bool(mods[1]) if len(mods) > 1 else False
        if k in ("reed", "xiao"):
            wind(k, tm + 0.004, p + voicing, d, vel + bright, ornament)
        elif k == "silk":
            if ornament:
                note(k, tm - 0.102, p + voicing - 2, 0.095, vel - 17)
            note(k, tm, p + voicing, max(0.16, d * 1.02), vel + bright, 0.008)
        else:
            note(k, tm, p + voicing, d * 0.96, vel + bright, 0.01)


def track(k):
    tr = mido.MidiTrack()
    tr.append(mido.MetaMessage("track_name", name=k, time=0))
    tr.append(mido.MetaMessage("set_tempo", tempo=600000, time=0))
    program, pan = channels[k]
    tr.append(mido.Message("program_change", program=program, time=0))
    for cc, value in [(7, 104), (10, pan), (91, 0), (93, 0), (11, 113)]:
        tr.append(mido.Message("control_change", control=cc, value=value, time=0))
    prev = 0
    for ix, msg in sorted(events[k], key=lambda x: x[0]):
        tr.append(msg.copy(time=ix - prev))
        prev = ix
    tr.append(mido.MetaMessage("end_of_track", time=max(0, 200 * pp - prev)))
    return tr


# Pitches are written explicitly, as are rests, pickups, grace notes and small dynamic changes.
progression = [
    "d",
    "o",
    "f",
    "d",
    "d",
    "b",
    "f",
    "c",
    "g",
    "d",
    "b",
    "a",
    "d",
    "f",
    "c",
    "g",
    "b",
    "f",
    "g",
    "a",
    "d",
    "c",
    "b",
    "f",
    "g",
    "a",
    "d",
    "b",
    "f",
    "c",
    "g",
    "a",
    "d",
    "d",
    "b",
    "c",
    "d",
    "f",
    "g",
    "a",
    "d",
    "g",
    "c",
    "d",
    "b",
    "f",
    "c",
    "a",
    "o",
    "o",
]
assert len(progression) == 50
# bass, open low strings, upper strings, and arpeggio
harmony = {
    "d": (38, [50, 57], [62, 65, 69], [50, 57, 62, 65, 69, 74]),
    "o": (38, [50, 57], [62, 69, 74], [50, 57, 62, 69, 74, 81]),
    "f": (41, [48, 53], [60, 65, 69], [53, 60, 65, 67, 69, 72]),
    "b": (34, [46, 53], [58, 62, 65], [46, 53, 58, 62, 65, 69]),
    "c": (36, [48, 55], [60, 64, 67], [48, 55, 60, 64, 67, 72]),
    "g": (31, [43, 50], [58, 62, 67], [43, 50, 55, 58, 62, 67]),
    "a": (33, [45, 52], [57, 62, 64], [45, 52, 57, 62, 64, 69]),
}


def accompaniment():
    for b, ch in enumerate(progression):
        t = b * 4
        bass, lo, hi, a = harmony[ch]
        if b >= 48:
            continue
        # The texture recedes in the bamboo grove and between groups of fights.
        level = (
            [
                72,
                43,
                52,
                64,
                56,
                56,
                62,
                58,
                60,
                62,
                62,
                59,
                66,
                64,
                67,
                62,
                58,
                62,
                65,
                68,
                55,
                51,
                58,
                54,
                57,
                70,
                73,
                68,
                72,
                75,
                73,
                78,
                82,
                76,
                78,
                75,
                73,
                74,
                81,
                87,
                74,
                52,
                62,
                79,
                80,
                84,
                88,
                82,
            ]
        )[b]
        stop = 1.65 if b == 47 else (3.24 if b in (11, 19, 25, 31, 39) else 4.02)
        for j, p in enumerate(lo + hi[:2]):
            if b in [1, 2, 4, 5, 6, 7, 20, 21, 41] and j >= 2:
                continue
            if b in [3, 8, 17, 24, 33] and j == 1:
                continue
            note("veil", t - 0.108 + j * 0.026, p, stop + 0.10, level * (0.94 - j * 0.039), 0.007)
        if b in (
            0,
            3,
            10,
            11,
            12,
            14,
            15,
            18,
            19,
            22,
            23,
            24,
            25,
            26,
            27,
            28,
            29,
            30,
            31,
            32,
            33,
            34,
            35,
            36,
            37,
            38,
            39,
            40,
            42,
            43,
            44,
            45,
            46,
            47,
        ):
            for j, p in enumerate(hi):
                if ch == "a" and j == 1 and b != 47:
                    note("bow", t - 0.018, p, 1.88, level - 4, 0.01)
                    note("bow", t + 1.91, 61, max(0.1, stop - 1.9), level - 11, 0.007)
                else:
                    note("bow", t - 0.05 + j * 0.012, p, stop, level - 9 - 2 * j, 0.007)
            for j in range(32):
                endfade = 1 if j <= 25 else 1 - ((j - 25) / 7) * 0.13
                ctl("bow", t + j / 8, 11, (82 + 28 * math.sin(math.pi * j / 32)) * endfade)
        if b in (0, 1, 2, 3, 20, 21, 41):
            note("cello", t, lo[0], 3.35, level + 1, 0.002)
        if b in range(4, 20) or b in range(22, 40) or b in range(42, 48):
            note("bass", t, bass, 1.48 if b < 26 else 0.84, level + 8, 0.002)
            if b not in (11, 19, 25, 31, 39, 47):
                note("bass", t + 2, bass + 7 if b % 2 else bass, 1.16, level - 6, 0.008)
                if b in (7, 9, 13, 14, 16, 18, 27, 29, 32, 34, 37, 38, 44, 46):
                    note("bass", t + 3.5, bass + 12, 0.39, level - 13, 0.011)
        if 4 <= b < 20 or 26 <= b <= 39 or 42 <= b <= 47:
            rhythm = [0, 1.5, 2, 3.25] if b % 2 == 0 else [0, 0.75, 2, 2.75, 3.5]
            if b in (11, 19, 31, 39, 47):
                rhythm = [0, 0.75, 1.5]
            if b in (4, 5, 16):
                rhythm = [0, 2, 3.5]
            for j, dt in enumerate(rhythm):
                note("pluck", t + dt, a[[0, 2, 1, 2, 3][j]], 0.31, level + 7 - (j % 2) * 11, 0.008)
        if b >= 26 and b <= 47 and b not in [40, 41]:
            # short, interlocking low string figures
            if b in (47,):
                rr = [0, 0.5, 1]
            elif b in (31, 39):
                rr = [0, 0.5, 1, 1.5, 2, 2.25, 2.5, 2.75]
            else:
                rr = [0, 0.75, 1, 1.5, 2, 2.75, 3.5] if b % 2 else [0, 0.5, 1.5, 2, 2.5, 3, 3.5]
            for j, dt in enumerate(rr):
                note(
                    "cello",
                    t + dt,
                    lo[[0, 0, 1, 0, 0, 1, 0, 1][j]],
                    rng.uniform(0.176, 0.35),
                    level - 8 + int(dt % 2 == 0) * 14,
                    0.008,
                )
        if b == 0 or b >= 47:
            continue
        if b in (1, 3, 17, 21, 25, 30, 33, 37, 41):
            inds = [(0, 0), (0.5, 1), (1.5, 3), (2, 4), (3.5, 2)]
        elif b % 4 == 2:
            inds = [(0, 0), (0.5, 2), (1, 4), (1.5, 3), (2, 1), (2.5, 2), (3, 3), (3.5, 4)]
        elif b % 4 == 3:
            inds = [(0, 1), (0.5, 2), (1, 3), (1.75, 4), (2.5, 2), (3, 1)]
        else:
            inds = [(0, 0), (0.5, 1), (1, 2), (1.5, 3), (2, 4), (2.5, 3), (3, 2), (3.5, 1)]
        if b in (11, 19, 25, 31, 39, 46):
            inds = inds[:5]
        if b in (
            4,
            5,
            6,
            7,
            8,
            9,
            10,
            12,
            13,
            14,
            15,
            20,
            21,
            22,
            23,
            24,
            25,
            27,
            29,
            32,
            36,
            38,
            40,
            42,
            44,
        ):
            for i, (dt, ix) in enumerate(inds):
                note("harp", t + dt, a[ix], 0.89, level + 6 - 6 * (i % 2), 0.01)
        if 12 <= b < 20 or 26 <= b < 40 or 42 <= b < 47:
            for i, (dt, ix) in enumerate(inds):
                if i % 2 == 0 and b < 26:
                    continue
                note("pipa", t + dt + 0.012, a[ix], 0.40 if i % 2 else 0.58, level + 4 - 4 * (i % 2), 0.006)
        if b in (26, 28, 30, 32, 34, 36, 38, 43, 44, 45, 46):
            for p in (lo[0], lo[1], hi[1]):
                note("brass", t + 0.01, p, 1.32, level - 3, 0.018)
                if b in (30, 32, 38, 43, 46):
                    note("brass", t + 2.47, p, 0.69, level - 12, 0.01)
    for j, p in enumerate([38, 50, 57, 62, 65, 69]):
        note("veil", 189.91 + j * 0.022, p, 6.55, 74 - 4 * j)
        if j < 4:
            note("bow", 190 + j * 0.008, p + 12, 4.66, 68 - 3 * j)
    note("bass", 190, 38, 2.96, 85)
    for j in range(49):
        ctl("veil", 192 + j / 8, 11, 110 * math.cos(math.pi * 0.5 * j / 48) ** 1.4)
        ctl("bow", 191 + j / 8, 11, 100 * math.cos(math.pi * 0.5 * j / 48) ** 1.3)
    note("cello", 190, 50, 4.4, 66)


def thematic():
    # D - F - G - A - C. The first call is answered by a four-note descent.
    A = [
        [
            (0, 0.85, 69, 6),
            (0.95, 0.39, 67, -4),
            (1.47, 0.35, 69),
            (2, 1.24, 74, 8, 1),
            (3.33, 0.24, 72, -9),
            (3.63, 0.28, 69, -4),
        ],
        [(0, 1.39, 65, 4, 1), (1.5, 0.38, 62, -7), (2, 0.66, 65), (2.78, 0.55, 67), (3.47, 0.36, 69, -4)],
        [
            (0, 1.13, 72, 8, 1),
            (1.22, 0.23, 69, -5),
            (1.5, 0.45, 67),
            (2, 0.80, 65),
            (2.97, 0.42, 67, -3),
            (3.48, 0.39, 65, -5),
        ],
        [(0, 1.80, 60, 4), (2, 0.30, 62, -2), (2.45, 0.47, 65), (3, 0.71, 67, 1)],
        [(0, 0.75, 70, 6), (0.89, 0.39, 69, -3), (1.47, 0.40, 67, -5), (2, 1.36, 62, 2)],
        [
            (0, 0.72, 65),
            (1, 0.48, 67, -4),
            (1.5, 0.39, 69, -3),
            (2, 1.17, 74, 5, 1),
            (3.21, 0.28, 72, -2),
            (3.5, 0.42, 69),
        ],
        [(0, 0.95, 65, 5), (1, 0.43, 62, -4), (1.5, 0.40, 60, -7), (2, 0.91, 58), (3, 0.76, 62, -1)],
        [(0, 1.76, 64, 7), (2, 0.83, 61, -2), (3.45, 0.30, 57, -7)],
    ]
    B2 = [
        [
            (0, 1.18, 74, 7, 1),
            (1.3, 0.38, 72, -3),
            (1.75, 0.26, 74, -1),
            (2, 1.27, 77, 5),
            (3.5, 0.38, 74, -2),
        ],
        [(0, 0.73, 72, 4), (1, 0.46, 69), (1.5, 0.42, 67, -5), (2, 1.40, 69, 1, 1)],
        [(0.25, 0.61, 67, -4), (1, 0.63, 69), (1.77, 0.24, 72, -3), (2, 1.22, 76, 6), (3.5, 0.32, 72, -5)],
        [
            (0, 1.1, 74, 4, 1),
            (1.22, 0.35, 70, -3),
            (1.62, 0.33, 69, -5),
            (2, 1.06, 67, 0),
            (3.33, 0.36, 62, -6),
        ],
        [
            (0, 0.80, 65, 6),
            (0.96, 0.44, 62, -2),
            (1.5, 0.41, 65),
            (2, 1.18, 70, 4, 1),
            (3.27, 0.25, 69),
            (3.60, 0.31, 67, -6),
        ],
        [(0, 1.43, 69, 5), (1.65, 0.26, 67, -4), (2, 1.12, 65, -3), (3.62, 0.28, 60, -5)],
        [
            (0, 0.70, 62, 5),
            (1, 0.40, 65, -1),
            (1.5, 0.37, 67),
            (2, 0.81, 70, 3),
            (2.93, 0.42, 69),
            (3.45, 0.39, 67, -6),
        ],
        [(0, 1.75, 69, 6, 1), (2, 0.69, 64), (3, 0.39, 61, -4), (3.47, 0.32, 57, -5)],
    ]
    strum(0.02, [38, 45, 50, 57, 62, 65, 69, 74], 86, 0.33)
    note("bell", 0.34, 74, 2.4, 62)
    note("silk", 1.5, 69, 0.43, 70)
    note("silk", 2, 65, 1, 78)
    note("silk", 3.27, 62, 1.39, 71)
    wind("xiao", 4.66, 57, 1.8, 62)
    wind("xiao", 6.51, 60, 0.42, 54)
    wind("xiao", 7.06, 62, 1.53, 73, True)
    strum(8.31, [53, 60, 65, 69, 72], 64, 0.48, "harp")
    note("silk", 9.11, 69, 1.27, 70)
    strum(9.82, [50, 57, 62, 69, 74], 79, 0.32)
    wind("reed", 10.11, 74, 2.22, 68, True)
    wind("reed", 12.44, 72, 0.44, 68)
    wind("reed", 13, 69, 1.73, 65)
    note("bell", 10.14, 81, 1.96, 49)
    note("silk", 13.51, 62, 1.2, 66)
    note("silk", 14.51, 65, 0.55, 63)
    note("silk", 15.02, 67, 0.73, 65)
    for j, m in enumerate(A):
        b = 4 + j
        sequence("silk", b, m, 0, 77 - j % 2 * 4)
        if j >= 2:
            sequence("reed" if j < 4 else "xiao", b, m, 12 if j in (2, 3) else 0, 66 + j)
        if j in (1, 4, 6):
            note("echo", b * 4 + 2, 74 if j != 4 else 70, 1.5, 63)
    for j, m in enumerate(B2):
        b = 12 + j
        sequence("reed" if j not in (4, 5) else "xiao", b, m, 0, 78 - 4 * (j % 2))
        if j in (0, 1, 6, 7):
            sequence("silk", b, m, 0, 69)
        else:
            sequence("echo", b, [x for x in m if x[0] % 1 == 0], 0, 59)
    strum(46.03, [45, 52, 57, 64, 69, 76], 66, 0.38, "harp")
    trem("silk", 60.17, 74, 1.32, 70)
    strum(67, [46, 53, 58, 62, 65], 67, 0.85)
    for t, p in [(23, 69), (40, 77), (50.5, 81), (66, 74), (73, 79)]:
        note("bell", t, p, 1.36, 55)
    # Pull back at the map. One exchange per pair of hub cuts.
    sequence("silk", 20, [(0, 1.23, 62, 7), (1.45, 0.32, 65), (2, 0.81, 69, 2), (3.59, 0.27, 72, -5)], 0, 72)
    wind("xiao", 82.72, 69, 1.1, 64)
    wind("xiao", 84.18, 67, 2.14, 72)
    strum(86.16, [48, 55, 60, 67, 72, 76], 65, 0.83, "harp")
    for t, p, d, v in [
        (88, 74, 1.37, 76),
        (89.53, 72, 0.39, 68),
        (90, 70, 1.66, 73),
        (92, 69, 1.25, 79),
        (93.41, 67, 0.43, 64),
        (94, 65, 1.75, 74),
        (96, 67, 1.39, 79),
        (97.4, 69, 0.44, 66),
        (98, 70, 0.92, 70),
        (99, 74, 0.73, 78),
        (100, 76, 1.51, 81),
        (101.6, 74, 0.34, 63),
        (102, 73, 1.36, 71),
    ]:
        wind("reed", t, p, d, v, t in (88, 94, 96, 100))
    for i, p in enumerate([65, 62, 60, 65, 62, 67, 64, 61]):
        note("silk", 88 + i * 2, p, 1.68, 79 if i % 2 == 0 else 69)
        note("echo", 89 + i * 2, p + 12, 0.65, 60)
    for j in range(4):
        note("bell", 88 + j * 4, [77, 72, 79, 76][j], 2.1, 54)
    # Reprise in a higher register, then a sequence of short calls over the fights.
    for j, m in enumerate(A[:4] + B2[6:]):
        b = 26 + j
        sequence("reed", b, m, 0, 83)
        sequence("silk", b, m, 0, 81)
        sequence("echo", b, [x for x in m if x[0] in (0, 2)], 0, 69)
    for t in (103.53, 127.6, 171.57):
        strum(t, [45, 50, 57, 62, 65, 69, 74], 84, 0.39)
    combat = [
        [(0, 1.76, 74, 7, 1), (2, 0.73, 69, 2), (3, 0.41, 72), (3.44, 0.42, 74)],
        [(0, 1.24, 77, 6, 1), (1.5, 0.34, 76, -4), (2, 1.62, 74, 6)],
        [(0.02, 0.85, 70, 6), (0.99, 0.41, 69), (1.51, 0.33, 67), (2, 1.35, 65, -3)],
        [(0, 1.35, 67, 5, 1), (1.43, 0.33, 69), (2, 1.21, 72, 3), (3.34, 0.29, 67, -4)],
        [(0, 1.68, 69, 6), (2, 1.34, 74, 7, 1)],
        [(0, 0.68, 72, 6), (0.96, 0.42, 69), (1.49, 0.4, 72), (2, 1.59, 77, 6, 1)],
        [(0, 0.65, 79, 7), (1, 0.42, 77), (1.5, 0.36, 74), (2, 1.22, 70, 3), (3.36, 0.48, 74, -2)],
        [(0, 0.99, 76, 7), (1, 0.44, 74), (1.5, 0.39, 72, -3), (2, 1.42, 73, 5)],
    ]
    for j, m in enumerate(combat):
        b = 32 + j
        sequence("xiao" if j in (2, 3, 4) else "reed", b, m, 0, 78 + j)
        sequence("silk", b, m, -12 if j in (0, 1, 5) else 0, 83)
        if j in (1, 3, 4, 7):
            trem("echo", b * 4 + 2.10, m[-1][2], 1.21, 71)
    strum(160, [38, 50, 57, 62, 65, 69, 74], 84, 0.32)
    wind("reed", 160.04, 74, 2.71, 83)
    note("bell", 161.12, 74, 1.95, 59)
    sequence("silk", 41, [(0, 1.1, 62), (1.37, 0.33, 65), (2, 0.93, 67), (3, 0.56, 70, 5)], 0, 71)
    wind("xiao", 164.22, 62, 1.61, 68)
    wind("xiao", 166, 67, 1.7, 71)
    sequence(
        "silk",
        42,
        [
            (0, 0.96, 67, 6),
            (1, 0.43, 69),
            (1.48, 0.41, 72),
            (2, 0.71, 76, 4),
            (2.97, 0.45, 72),
            (3.48, 0.4, 69),
        ],
        0,
        77,
    )
    for j, m in enumerate([B2[0], B2[4], B2[5], B2[2]]):
        b = 43 + j
        sequence("reed", b, m, 0, 85)
        sequence("silk", b, m, 0, 81)
        sequence("echo", b, [x for x in m if x[0] in (0, 2)], 0, 72)
    wind("reed", 187.97, 76, 0.57, 84)
    wind("reed", 188.62, 73, 0.87, 80)
    note("silk", 188, 64, 0.45, 86)
    note("silk", 188.55, 69, 0.39, 72)
    note("silk", 189.03, 73, 0.67, 76)
    # The final character resolves to a single ringing string.
    strum(190.04, [38, 50, 57, 62, 65, 69, 74], 81, 0.47)
    wind("xiao", 190.21, 74, 2.55, 75)
    note("bell", 190.52, 74, 2.58, 61)
    note("harp", 191.96, 57, 2.11, 72)
    note("silk", 192.28, 69, 1.72, 69)
    note("silk", 193.57, 65, 0.73, 62)
    note("silk", 194.29, 62, 2.36, 72)
    note("harp", 195.07, 74, 2.52, 61)


def drums():
    hits = [(0, 38, 93), (2, 45, 67), (10, 38, 66), (15.51, 45, 59)]
    for b in (
        [6, 8, 9, 10, 11, 12, 14, 16, 18, 19, 22, 24, 25] + list(range(26, 41)) + [42, 43, 44, 45, 46, 47]
    ):
        t = b * 4
        v = 67 if b < 22 else 84 if b < 32 else 90
        hits.append((t, 38, v))
        if b not in (11, 19, 25, 31, 39, 40, 47):
            hits.extend([(t + 1.5, 45, v - 17), (t + 2.5, 38, v - 10)])
            if b in [9, 14, 18, 27, 29, 33, 37, 44, 46]:
                hits.append((t + 3.5, 43, v - 17))
        elif b not in (40, 47):
            for j in range(6):
                hits.append((t + 2 + j * 0.25, [38, 45, 38, 45, 45, 38][j], v - 24 + j * 4))
    hits.append((190, 38, 94))
    for t, p, v in hits:
        note("drum", t, p, 0.42, v, 0.004)


def compose(folder, soundfont=None, fluidsynth="fluidsynth"):
    events.clear()
    rng.seed(471809)
    accompaniment()
    thematic()
    drums()
    folder.mkdir(parents=True, exist_ok=True)
    for k in channels:
        mid = mido.MidiFile(ticks_per_beat=pp)
        mid.tracks.append(track(k))
        midi = folder / (k + ".mid")
        mid.save(midi)
        if soundfont:
            subprocess.run(
                [
                    str(fluidsynth),
                    "-ni",
                    "-q",
                    "-g",
                    "0.62",
                    "-C",
                    "0",
                    "-R",
                    "0",
                    "-F",
                    str(folder / (k + ".wav")),
                    "-r",
                    str(R),
                    "-T",
                    "wav",
                    "-O",
                    "float",
                    str(soundfont),
                    str(midi),
                ],
                check=True,
            )
