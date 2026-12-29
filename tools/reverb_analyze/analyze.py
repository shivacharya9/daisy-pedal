"""Measure reverb impulse responses (WAV files whose sound starts with a click).

Per file: total delay to the first sound, energy build-up, normalised echo
density (Abel & Huang 2006: 1 = as dense as noise), T60 per octave, the arrival
time of each octave (dispersion), left/right correlation, and how peaky the late
spectrum is (metallic ringing).

usage: analyze.py ir.wav [more.wav ...]
"""
import sys
import numpy as np
from scipy.io import wavfile
from scipy.signal import butter, sosfiltfilt, resample_poly
from scipy.special import erfc

BANDS = [125, 250, 500, 1000, 2000, 4000, 8000]


def load(path):
    fs, x = wavfile.read(path)
    x = x.astype(float) / (np.iinfo(x.dtype).max if x.dtype.kind == "i" else 1)
    x = x if x.ndim == 2 else np.stack([x, x], 1)
    if fs == 48000:
        x, fs = resample_poly(x, 1, 2, axis=0), 24000
    start = np.argmax(np.abs(x).max(1) > 0.02 * np.abs(x).max())
    return fs, x[max(0, start - 12) :], start / fs


def band(x, f, fs):
    return sosfiltfilt(butter(3, [f / 1.41, min(f * 1.41, 0.49 * fs)], "band", fs=fs, output="sos"), x)


def t60(x, fs, top=-5, bottom=-35):
    e = np.cumsum(x[::-1] ** 2)[::-1]
    db = 10 * np.log10(e / e[0] + 1e-15)
    a, b = np.argmax(db < top), np.argmax(db < bottom)
    return (b - a) / fs * 60 / (top - bottom) if b > a else float("nan")


def echo_density(x, fs, ms):
    n, c = int(0.02 * fs), int(ms * 1e-3 * fs)
    w = np.hanning(n)
    w /= w.sum()
    s = x[max(0, c - n // 2) : max(0, c - n // 2) + n]
    sigma = np.sqrt((w * s**2).sum())
    return (w * (np.abs(s) > sigma)).sum() / erfc(1 / np.sqrt(2))


def analyze(path):
    fs, x, start = load(path)
    m = x[:, 0]
    print(f"{path.split('/')[-1]}: first sound at {start * 1000:.1f} ms")
    env = lambda a, b: 10 * np.log10(np.mean(m[int(a * fs / 1000) : int(b * fs / 1000)] ** 2) + 1e-15)
    edges = [0, 5, 10, 20, 30, 40, 60, 80, 100, 130, 160, 200, 300]
    ref = env(200, 300)
    print("  level dB re 200-300 ms:", " ".join(f"{a}ms:{env(a, b) - ref:+.0f}" for a, b in zip(edges, edges[1:])))
    print("  echo density:", " ".join(f"{t}ms:{echo_density(m, fs, t):.2f}" for t in (10, 20, 40, 60, 100, 150, 300, 600)))
    print("  T60 s:", " ".join(f"{f}:{t60(band(m, f, fs), fs):.2f}" for f in BANDS))
    arr = []
    for f in BANDS[:-1]:
        t = []
        for ch in x.T:
            e = np.cumsum(band(ch, f, fs)[: int(0.3 * fs)] ** 2)
            t.append(np.argmax(e > 0.05 * e[-1]) / fs * 1000)
        arr.append(f"{f}:{t[0]:.1f}/{t[1]:.1f}")
    print("  arrival ms L/R:", " ".join(arr))
    print(f"  L/R correlation {np.corrcoef(x.T)[0, 1]:+.2f}")
    # Late spectrum: noise-like tails have a log-magnitude spread of ~5.6 dB.
    a = int(1.0 * fs)
    if len(m) > a + fs:
        s = 20 * np.log10(np.abs(np.fft.rfft(m[a : a + fs] * np.hanning(fs))) + 1e-12)
        s = s[200:3000]
        trend = np.convolve(s, np.ones(101) / 101, "same")
        r = (s - trend)[60:-60]
        print(f"  late spectrum spread {r.std():.1f} dB, highest peak {r.max():+.1f} dB")


for p in sys.argv[1:]:
    analyze(p)
