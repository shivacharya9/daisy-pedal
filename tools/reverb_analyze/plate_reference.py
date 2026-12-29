"""Impulse response of a real steel plate, from physics.

An EMT 140 is a 2 x 1 m sheet of 0.5 mm steel. A thin plate obeys Kirchhoff's
equation, and with simply supported edges its resonances are known exactly:
    f(m, n) = pi/2 * k * ((m/a)^2 + (n/b)^2),  k = h sqrt(E / (12 rho (1 - nu^2)))
so its impulse response is a sum of ~13000 decaying sines up to 10 kHz. That is
far too slow for the pedal, but it is the yardstick for effects/plate: build-up,
dispersion ("chirp") and left/right difference are all in there.

The decay times are NOT physics: they are set to match the pedal's T60 curve, so
that comparing the two compares everything else.

usage: plate_reference.py out.wav [t60_seconds] [seconds]
"""
import sys
import numpy as np
from scipy.io import wavfile

FS = 24000


def t60_curve(f, t60, high=0.2, ref=6000.0):
    """Shape of the pedal's damping: excess loss grows as f^2, like a one-pole's."""
    return t60 / (1 + (1 / high - 1) * (f / ref) ** 2)


def plate_ir(t60=4.0, seconds=4.0, a=2.0, b=1.0, h=0.0005, fmax=10000.0):
    k = h * np.sqrt(2e11 / (12 * 7850 * (1 - 0.3**2)))
    m, n = np.meshgrid(np.arange(1, 400), np.arange(1, 200), indexing="ij")
    f = np.pi / 2 * k * ((m / a) ** 2 + (n / b) ** 2)
    ok = f < fmax
    m, n, f = m[ok], n[ok], f[ok]
    phi = lambda x, y: np.sin(np.pi * m * x) * np.sin(np.pi * n * y)
    src = phi(0.47, 0.41)
    amp = np.stack([src * phi(0.22, 0.63), src * phi(0.83, 0.37)])  # two pickups
    sigma = 6.9078 / t60_curve(f, t60)
    N = int(seconds * FS)
    y = np.zeros((2, N))
    block = 512
    t = np.arange(block) / FS
    basis = np.exp((-sigma + 2j * np.pi * f)[:, None] * t[None])
    step = np.exp((-sigma + 2j * np.pi * f) * block / FS)
    state = amp.astype(complex)
    for i in range(0, N - block + 1, block):
        y[:, i : i + block] = (state @ basis).real
        state = state * step
    return (y / np.abs(y).max()).T, len(f)


if __name__ == "__main__":
    t60 = float(sys.argv[2]) if len(sys.argv) > 2 else 4.0
    ir, count = plate_ir(t60, float(sys.argv[3]) if len(sys.argv) > 3 else t60)
    wavfile.write(sys.argv[1], FS, ir.astype(np.float32))
    print(f"{count} resonances up to 10 kHz ({count / 10000:.2f} per Hz)")
