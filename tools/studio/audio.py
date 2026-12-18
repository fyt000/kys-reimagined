"""48 kHz sample processing shared by the historical score and new captures."""

import math
from fractions import Fraction
from functools import lru_cache

import numpy as np
import soundfile as sf
from scipy import signal
from scipy.ndimage import maximum_filter1d, uniform_filter1d

R = 48000


def db(db):
    return 10 ** (db / 20)


def level(amp):
    return 20 * np.log10(np.maximum(1e-9, amp))


def normalize(x):
    return x / (abs(x).max() + 1e-9)


def filt(x, lo=0, hi=0, order=2):
    if lo and hi:
        sos = signal.butter(order, [lo, hi], btype="bandpass", fs=R, output="sos")
    elif lo:
        sos = signal.butter(order, lo, btype="highpass", fs=R, output="sos")
    else:
        sos = signal.butter(order, hi, btype="lowpass", fs=R, output="sos")
    return signal.sosfilt(sos.astype("f"), x, axis=0).astype("f")


def fade(x, l=0.005, r=0.025):
    a = min(len(x), round(l * R))
    b = min(len(x), round(r * R))
    if a:
        x[:a] *= np.linspace(0, 1, a).reshape((-1,) + (1,) * (x.ndim - 1))
    if b:
        x[-b:] *= np.linspace(1, 0, b).reshape((-1,) + (1,) * (x.ndim - 1))
    return x


def put(tr, tm, wave, gain=1, pan=0):
    left = round(R * tm)
    end = min(len(tr), left + len(wave))
    if left < 0:
        wave = wave[-left:]
        left = 0
    if end <= left:
        return
    z = wave[: end - left].reshape(end - left, -1)
    tr[left:end] += z * np.array([gain * math.sqrt(1 - pan), gain * math.sqrt(1 + pan)], dtype="f")


@lru_cache(None)
def resolve_sample(game, name, i):
    source = game / "sound" / f"{name}{i:02d}.wav"
    x, sr = sf.read(source, dtype="float32")
    if x.ndim == 2:
        x = x.mean(axis=1)
    f = Fraction(R, sr)
    x = signal.resample_poly(x, f.numerator, f.denominator)
    x = filt(x, 115, 4880, 2)
    return normalize(fade(x, 0.0025, 0.030))


def ceiling(x, goal=-1.8):
    # Stereo-linked lookahead limiter with a soft knee.
    y = np.max(abs(x), axis=1)
    peak = maximum_filter1d(y, round(R * 0.019))
    z = np.maximum(1, peak / db(goal - 0.3))
    env = uniform_filter1d(1 / z, round(R * 0.007))
    release = uniform_filter1d(env, round(R * 0.088))
    env = np.minimum(env, release)
    out = x * env[:, None]
    print(
        "Limiter max dB",
        round(float(level(env.min())), 3),
        "fraction over 1dB",
        round(float(np.mean(env < db(-1))), 4),
    )
    return out
