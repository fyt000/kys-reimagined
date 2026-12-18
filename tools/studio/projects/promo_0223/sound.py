import collections
import json
import math
import random
from fractions import Fraction

import mido
import numpy as np
import soundfile as sf
from scipy import ndimage, signal

from tools.studio.audio import (
    R,
    ceiling,
    db,
    fade,
    filt,
    level,
    normalize,
    put,
    resolve_sample,
)
from tools.studio.projects.promo_0223.score import BEAT, T
from tools.studio.projects.promo_0223.timeline import FPS, TRACKS, shots

rand = np.random.default_rng(6124720)


def empty():
    return np.zeros((T, 2), "f")


def pl(x):
    return np.exp(-np.maximum(0, x))


def tsec(dur):
    return np.arange(round(dur * R)) / R


def heat(x):
    a = np.sqrt(np.mean(x.reshape(200, BEAT, 2) ** 2, axis=(1, 2)))
    return np.array([level(abs(x).max()), level(np.mean(x**2) ** 0.5), level(np.percentile(a, 95))]).round(2)


def respeed(x, r):
    f = Fraction(r).limit_denominator(90)
    return signal.resample_poly(x, f.denominator, f.numerator, axis=0).astype("f")


def air(t, lo, hi):
    return normalize(filt(rand.normal(size=len(t)).astype("f"), lo, hi, 2))


def drum(strength=0.7, bottom=59):
    t = tsec(1.56)
    p = math.tau * (t * bottom + (bottom * 0.84) * (1 - np.exp(-37 * t)) / 37)
    octave = (
        np.sin(p) * pl(t * 4.90)
        + 0.65 * np.sin(1.509 * p + 0.26) * pl(t * 8.8)
        + 0.45 * np.sin(2.183 * p + 0.53) * pl(t * 9.1)
    )
    octave += 0.26 * np.sin(p * 2.871) * pl(t * 12.29) + 0.215 * np.sin(p * 3.82) * pl(t * 17)
    octave += 0.19 * np.sin(t * math.tau * bottom * 0.68) * pl(t * 5.0)
    noise = air(t, 109, 630) * 1.1 * pl(t * 20) + air(t, 830, 4200) * 0.57 * pl(t * 43)
    hit = normalize(fade(np.tanh((octave + noise) * (0.79 + strength * 0.4)), 0.001, 0.1))
    return hit.astype("f")


def stone(p=0.8, high=False):
    t = tsec(0.37 if high else 0.28)
    f = p * (1715 if high else 710)
    x = np.sin(f * math.tau * t) * pl(t * 56)
    for a, r, d in [(0.72, 1.21, 75), (0.42, 2.015, 38), (0.29, 3.053, 106), (0.60, 0.48, 54)]:
        x += a * np.sin(f * r * math.tau * t) * pl(d * t)
    x += (
        air(
            t,
            350,
            5400,
        )
        * 1.34
        * pl(t * 96)
    )
    return normalize(fade(x, 0.00065, 0.05)).astype("f")


def shimmer(p=74, d=2.9):
    t = tsec(d)
    hz = 440 * 2 ** ((p - 69) / 12)
    x = sum(
        a * np.sin(t * math.tau * r * hz) * pl(c * t)
        for a, r, c in [
            (1, 1, 1.9),
            (0.46, 1.004, 2.0),
            (0.27, 2.006, 3.5),
            (0.123, 2.71, 4.8),
            (0.11, 3.01, 4.3),
            (0.13, 4.24, 6),
        ]
    )
    x += air(t, 640, 6400) * pl(t * 80) * 0.07
    return normalize(fade(x, 0.002, 0.30)).astype("f")


def swish(d=1.1, tone=1):
    t = tsec(d)
    s = t / d
    ripple = air(t, 110, 840) * 0.61 + air(t, 600, 3300) * 0.28 + air(t, 2400, 7800) * 0.091
    y = np.sin(np.pi * s) ** 3 * ripple * (0.1 + s)
    y += 0.085 * np.sin(math.tau * (322 * 2 ** (-3 * s) * t * tone)) * np.sin(s * math.pi) ** 6
    return normalize(fade(y)).astype("f")


def gust(d, harsh=0):
    t = tsec(d)
    x = air(t, 73, 570) + air(t, 740, 3100) * (0.18 + harsh) + 0.16 * air(t, 4070, 7690)
    return normalize(x * np.sin(math.pi * t / d) ** 1.3).astype("f")


def windline(folder):
    # Warm bamboo flute, with breath, initial pitch scoop, chiff and delayed finger vibrato.
    lead = empty()
    tm = 0
    starts = collections.defaultdict(list)
    for ev in mido.MidiFile(folder / "reed.mid"):
        tm += ev.time
        if ev.type == "note_on":
            starts[ev.note].append((tm, ev.velocity))
        if ev.type != "note_off":
            continue
        onset, v = starts[ev.note].pop(0)
        dur = tm - onset
        t = tsec(dur + 0.17)
        amp = np.clip((v / 82) ** 1.7, 0.31, 1.39)
        hz = 440 * 2 ** ((ev.note - 69) / 12)
        randphase = rand.uniform(-0.8, 0.8)
        vib = np.sin(t * math.tau * rand.uniform(4.9, 5.93) + randphase) * np.clip((t - 0.084) * 3.6, 0, 1)
        small = ndimage.gaussian_filter1d(rand.normal(size=len(t) // 200 + 2), 1.7)
        flutter = np.interp(np.arange(len(t)), np.arange(len(small)) * 200, small)
        fc = hz * (
            1.0
            + vib * 0.0038
            + flutter * 0.0033
            - rand.uniform(0.014, 0.042) * pl(t * 35)
            - 0.012 * np.clip((t - dur + 0.028) * 6, 0, 1)
        )
        ph = np.cumsum(fc) * (math.tau / R)
        env = (1 - pl(t * 56)) * pl((t - dur + 0.012) * 27) * (1 + 0.086 * vib + 0.04 * flutter)
        z = (
            np.sin(ph)
            + (0.24 + 0.09 * amp + 0.11 * pl(t * 18)) * np.sin(2 * ph + 0.1)
            + 0.113 * np.sin(3 * ph - 0.7)
            + 0.048 * np.sin(4 * ph)
            + 0.015 * np.sin(5 * ph)
        )
        breath = air(t, 660, 5400) * (0.13 + 0.21 * pl(t * 47)) + air(t, hz * 0.9, hz * 1.06) * 0.10
        w = fade((z + breath) * env, 0.004, 0.038).astype("f")
        put(lead, onset - 0.006, w, 0.108 * amp, 0.063)
    return lead


def hall(x, gain=1, duration=2.56, predelay=0.029, hi=6250):
    # Two decorrelated chambers with early reflections and progressive frequency damping.
    work = empty()
    base = x.mean(axis=1)
    for ch in range(2):
        t = tsec(duration)
        ir = rand.normal(size=len(t)).astype("f")
        ir = (
            filt(ir, 175, hi) * np.exp(-t / duration * 9.14)
            + filt(ir, 141, 1870) * np.exp(-t / duration * 5.88) * 1.11
        )
        ir *= 1 - np.exp(-t * 60)
        ir = ir / np.sqrt(np.sum(ir**2))
        for j, k in enumerate([0.007, 0.021, 0.034, 0.056, 0.077, 0.094]):
            ir[round(R * (k + rand.uniform(-0.004, 0.004)))] += (1 if j % 2 else -1) * (0.241 - j * 0.022)
        ir = np.concatenate([np.zeros(round((predelay + 0.00097 * ch) * R)), ir]).astype("f")
        work[:, ch] = signal.oaconvolve(base, ir, mode="full")[:T] * gain
    return work


def stonegrid():
    bus = empty()
    srng = random.Random(9901)
    for b in list(range(4, 20)) + list(range(24, 40)) + [42, 43, 44, 45, 46, 47]:
        v = 0.59 if b < 20 else (0.86 if b < 26 else 1)
        arr = (
            ([0, 2.5] if b % 2 == 0 else [0, 1.5, 3])
            if b < 26
            else ([0, 1.5, 2.0, 3.5] if b % 2 == 0 else [0, 0.75, 2.5])
        )
        if b in [4, 5, 24]:
            arr = [0]
        if b in [11, 19, 25, 31, 39, 47]:
            arr = [0, 0.75, 1.25]
        for i, at in enumerate(arr):
            g = (0.172 if i == 0 else 0.098) * v * srng.uniform(0.91, 1.03)
            put(
                bus,
                0.6 * (b * 4 + at),
                drum(g * 3, srng.uniform(53, 58) if not i else srng.uniform(75, 93)),
                g,
                0 if not i else srng.uniform(-0.19, 0.19),
            )
        if b in (11, 19, 25, 31, 39, 46):
            for j in range(6):
                put(
                    bus,
                    0.6 * (4 * b + 2 + j * 0.25),
                    drum(0.6, 92 + 4 * j),
                    0.038 + j * 0.010,
                    (j % 2 - 0.5) * 0.45,
                )
        if b >= 26 and b != 47:
            for j in [1, 3, 5, 7]:
                if b in (31, 39, 46) and j == 7:
                    continue
                put(
                    bus,
                    0.6 * (4 * b + j * 0.5) + srng.uniform(-0.012, 0.012),
                    stone(0.55 + srng.uniform(-0.1, 0.1)),
                    srng.uniform(0.013, 0.024),
                    -0.34,
                )
        if b < 20 and b % 2 == 0:
            for x in (1, 1.5, 3.0):
                put(bus, 0.6 * (4 * b + x), stone(0.48), 0.016, 0.42)
    for beat, g, s in [
        (0, 0.226, 50),
        (4, 0.074, 54),
        (10, 0.118, 55),
        (40, 0.105, 57),
        (88, 0.112, 53),
        (104, 0.13, 51),
        (128, 0.175, 57),
        (140, 0.143, 55),
        (151, 0.135, 52),
        (158, 0.18, 52),
        (161, 0.16, 56),
        (165, 0.11, 60),
        (172, 0.13, 54),
        (180.5, 0.20, 59),
        (187, 0.165, 52),
        (190, 0.25, 50),
    ]:
        put(bus, beat * 0.60, drum(0.85, s), g)
    for beat in (4, 16, 32, 50.5, 66, 88, 104, 111, 119, 128, 140, 151, 161, 172, 180.5, 190):
        d = 1.02 if beat in (16, 88, 104, 128, 161, 190) else 0.55
        a = swish(d, 1.8)
        put(bus, beat * 0.6 - d * 0.64, a, 0.028 if beat < 100 else 0.037, -0.31)
        put(bus, beat * 0.6 - d * 0.63, respeed(a, 0.981), 0.023, 0.65)
    return bus


def musicmix(folder):
    dry = empty()
    rev = empty()
    wind = windline(folder)
    # p95 RMS targets in dBFS, high-pass and low-pass cutoffs, ambience send.
    cfg = {
        "silk": (-25.5, 115, 11600, 0.41),
        "echo": (-35, 280, 7800, 0.39),
        "reed": (-35.0, 290, 6400, 0.39),
        "xiao": (-27.0, 180, 7100, 0.42),
        "harp": (-32.8, 99, 8400, 0.31),
        "bell": (-38.1, 360, 8900, 0.55),
        "pipa": (-36.8, 180, 7400, 0.26),
        "pluck": (-33.8, 86, 5600, 0.32),
        "bass": (-29.7, 38, 1550, 0.075),
        "cello": (-33, 84, 4600, 0.25),
        "veil": (-32.9, 100, 7900, 0.37),
        "bow": (-32, 174, 7500, 0.34),
        "brass": (-34, 140, 4900, 0.33),
        "drum": (-33.8, 51, 2700, 0.21),
    }
    for k, (goal, low, high, wet) in cfg.items():
        y, _sr = sf.read(folder / (k + ".wav"), frames=T, dtype="float32")
        y = filt(y, low, high)
        y *= db(goal - heat(y)[2])
        if k in ("silk", "echo", "harp", "bell"):
            y = 0.27 * np.tanh(y / 0.27)
        if k == "reed":
            y += wind * db(-26.95 - heat(wind)[2])
        dry += y
        rev += y * wet
    drumBus = stonegrid()
    dry += drumBus
    rev += drumBus * 0.22
    dry += hall(rev, 0.80)
    dry += hall(rev, 0.31, 0.78, 0.008, 9000)
    sf.write(folder / "original.wav", dry, R, subtype="FLOAT")
    print("Music", heat(dry))
    return dry


def fx(game):
    bed = empty()
    events = empty()
    room = empty()
    rr = random.Random(4625)
    hits = []
    cues = json.loads((TRACKS / "sounds.json").read_text(encoding="utf8"))
    for shot in shots:
        if shot.ui:
            actions = (TRACKS / (shot.name + ".events")).read_text().splitlines()
            for action in actions:
                k, kind, x, _y = action.split()
                tm = (shot.start + int(k) - shot.src) / FPS
                if not shot.start / FPS <= tm < shot.end / FPS:
                    continue
                pan = (float(x) / 640 - 1) * 0.32
                if kind == "d":
                    put(events, tm, stone(rr.uniform(0.72, 0.96)), 0.087, pan)
                if kind == "u":
                    drag = shot.name in ("u_buy", "u_third", "u_merge", "u_array")
                    put(events, tm, stone(rr.uniform(0.93, 1.18), drag), 0.104 if drag else 0.057, pan)
                    if drag:
                        put(events, tm - 0.432, swish(0.481, 1.44), 0.024, pan * 0.6)
                        put(events, tm + 0.014, stone(0.62), 0.077, pan)
                    if drag or (shot.name in ("u_select", "u_gift2", "u_book") and float(x) > 1030):
                        n = {
                            "u_buy": 74,
                            "u_third": 72,
                            "u_merge": 81,
                            "u_array": 69,
                            "u_select": 77,
                            "u_gift2": 74,
                            "u_book": 69,
                        }[shot.name]
                        put(events, tm + 0.026, shimmer(n, 1.1), 0.042, pan)
                        if shot.name == "u_merge":
                            put(events, tm + 0.14, shimmer(86, 1.9), 0.036, -pan)
                if kind == "w":
                    put(events, tm, stone(0.54), 0.026, -0.24)
        if not shot.battle:
            continue
        # Selected native attacks and impacts, in source frames.
        for t, k, i in cues[shot.name]:
            tm = (shot.start + t - shot.src) / FPS
            w = resolve_sample(game, k, i)
            energy = float(np.sqrt(np.mean(w**2)))
            w = w[: round(0.52 * R)]
            vol = 0.0141 if k == "e" else 0.0162
            gain = np.clip(vol / max(0.035, energy), 0.037, 0.112) * rr.uniform(0.81, 1.11)
            if shot.name in ("v_bridge2", "c_brook", "c_sweep"):
                gain *= 1.16
            if shot.name == "c_petal":
                gain *= 0.88
            p = rr.uniform(-0.36, 0.36)
            put(events, tm, fade(w.copy(), 0.001, 0.07), gain, p)
            hits.append((shot.name, t, k, i))
    print(
        "Foley",
        len(hits),
        "time-locked attacks from",
        len({(k, i) for _, _, k, i in hits}),
        "game samples",
    )
    for t, w in [(3, 0.35), (5, 0.40), (7.03, 0.42), (8.97, 0.4)]:
        put(bed, t, gust(1.76), 0.025, -0.4)
    for t in [1.96, 5.49, 52.35, 56.62, 61.8, 113.92]:
        put(bed, t, gust(4.23), 0.026, -0.51)
        put(bed, t + 0.16, gust(4.04), 0.026, 0.59)
    for t in cues["footsteps"]:
        sec = (t - 14) / FPS + 2.40
        z = tsec(0.175)
        audio = (air(z, 195, 1000) * 0.73 + 0.35 * air(z, 1300, 4400)) * np.exp(-28 * z)
        audio += np.sin(z * 2 * np.pi * rr.uniform(98, 133)) * np.exp(-31 * z) * 0.35
        put(
            events,
            sec,
            normalize(fade(audio, 0.006, 0.031)),
            rr.uniform(0.038, 0.053),
            rr.uniform(-0.08, 0.08),
        )
    for tm, hz, d, span, p in [
        (3.79, 2030, 0.23, 640, -0.61),
        (4.12, 2430, 0.155, -325, -0.48),
        (52.98, 2410, 0.211, 435, 0.40),
        (53.24, 2350, 0.248, -341, 0.50),
        (55.71, 2963, 0.11, -517, -0.29),
        (55.87, 3040, 0.125, -595, -0.43),
    ]:
        t = tsec(d)
        fr = hz + np.sin(t * math.pi / d * 0.84) * span + 42 * np.sin(math.tau * t * 19)
        bird = np.sin(np.cumsum(fr) * math.tau / R) * np.sin(t * math.pi / d) ** 2
        put(bed, tm, bird, 0.0062, p)
    for beat in (
        9.94,
        40.20,
        88,
        90,
        92,
        94,
        96,
        98,
        100,
        102,
        104.17,
        105.19,
        106.15,
        107.08,
        108.21,
        140.67,
        161.1,
        190.45,
        194.71,
    ):
        vol = 0.052 if beat in (9.94, 161.1, 190.45) else 0.032
        put(events, beat * 0.6, stone(0.64), vol, rr.uniform(-0.24, 0.24))
    for beat, d, pan in [
        (1.62, 0.38, 0.2),
        (29, 0.31, -0.6),
        (46, 0.35, 0.3),
        (57, 0.23, -0.4),
        (61, 0.33, 0.21),
        (81.5, 0.21, -0.4),
        (104, 0.31, 0.3),
        (115, 0.33, -0.4),
        (122, 0.28, 0.37),
        (124.5, 0.31, 0.2),
        (134, 0.31, -0.43),
        (145, 0.30, 0.33),
        (155.5, 0.35, -0.2),
        (158, 0.4, 0.35),
        (187, 0.315, 0.28),
        (189.4, 0.42, 0.29),
    ]:
        put(events, beat * 0.6 - d * 0.47, swish(d, 2.1), 0.049, pan)
    for t in (0.148, 1.66, 92.07, 95.88, 109.21, 112.64, 113.47):
        put(events, t, drum(0.71, 83), 0.102, -0.14)
    room += events + bed
    room += hall(events, 0.27, 1.1, 0.016, 5500)
    room += hall(bed, 0.38, 2.4, 0.031, 5900)

    return room


def master(footage, folder, synthesize=False, redo_fx=False):
    source = footage.directory / "audio"
    rand.bit_generator.state = np.random.default_rng(6124720).bit_generator.state
    dry = musicmix(folder) if synthesize else sf.read(source / "original.wav", dtype="float32")[0]
    rand.bit_generator.state = np.random.default_rng(6124720).bit_generator.state
    room = (
        fx(footage.directory / "v23/work/game-dev")
        if redo_fx
        else sf.read(source / "effects.wav", dtype="float32")[0]
    )
    print("Original", heat(dry), "Effects", heat(room))
    mix = filt(dry + room * 1.18, 29, 18100)
    y = ceiling(mix * db(3.18))
    fade(y, 0.016, 1.57)
    print("Master", heat(y), "corr", np.corrcoef(y.T)[0, 1])
    sf.write(folder / "mix.wav", y, R, subtype="PCM_24")
    solo = fade(ceiling(dry * db(2.90)), 0.012, 1.65)
    sf.write(folder / "score.wav", solo, R, subtype="PCM_24")
