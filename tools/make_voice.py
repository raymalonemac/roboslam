#!/usr/bin/env python3
"""Synthesizes the RoboSlam demo voice: a male voice saying "RoboSlam".

A small formant synthesizer (Klatt-style cascade): a glottal pulse train
with jitter and breath noise drives five resonators whose frequencies glide
between phoneme targets; noise sources make the "b" burst and the "s".
Original work, MIT licence. Usage: python3 tools/make_voice.py out.wav
"""
import sys, math
import numpy as np
from scipy.io import wavfile

SR = 48000
rng = np.random.default_rng(1977)

# Phoneme segments: (name, seconds, voicing amp, frication amp, F1..F4, BW1..BW4, frication centre, frication BW)
F = lambda a, b, c, d: (a, b, c, d)
SEG = [
    ('-',   0.06, 0.0,  0.0,  F(500, 1500, 2500, 3500), F(90, 110, 160, 250), 0, 0),
    ('r',   0.075, 0.55, 0.0, F(330, 1060, 1380, 3150), F(70, 100, 120, 250), 0, 0),
    ('o',   0.10, 1.0,  0.0,  F(480, 880, 2450, 3300), F(60, 80, 150, 250), 0, 0),
    ('u',   0.075, 0.9, 0.0,  F(410, 1000, 2350, 3300), F(60, 90, 150, 250), 0, 0),
    ('bc',  0.060, 0.07, 0.0, F(200, 900, 2100, 3200), F(120, 150, 200, 300), 0, 0),
    ('bb',  0.012, 0.15, 0.18, F(300, 1000, 2200, 3200), F(120, 150, 200, 300), 1400, 1800),
    ('o2',  0.085, 0.78, 0.0, F(480, 880, 2450, 3300), F(60, 80, 150, 250), 0, 0),
    ('u2',  0.05, 0.6,  0.0,  F(420, 980, 2350, 3300), F(60, 90, 150, 250), 0, 0),
    ('s',   0.150, 0.0, 0.60, F(400, 1600, 2600, 3500), F(200, 200, 250, 300), 6200, 3000),
    ('l',   0.065, 0.6, 0.0,  F(380, 950, 2650, 3350), F(60, 100, 150, 250), 0, 0),
    ('ae',  0.230, 1.0, 0.0,  F(690, 1660, 2450, 3400), F(70, 100, 150, 250), 0, 0),
    ('m',   0.150, 0.42, 0.0, F(280, 1050, 2200, 3300), F(90, 250, 300, 350), 0, 0),
    ('-',   0.14, 0.0, 0.0,   F(280, 1050, 2200, 3300), F(90, 250, 300, 350), 0, 0),
]

def tracks():
    """Per-sample parameter tracks: steps between phoneme targets, joined by
    raised-cosine crossfades centred on each boundary."""
    total = sum(s[1] for s in SEG)
    n = int(total * SR)
    t = np.arange(n) / SR
    bounds = np.cumsum([0] + [s[1] for s in SEG])
    idx = np.clip(np.searchsorted(bounds, t, side='right') - 1, 0, len(SEG) - 1)
    def track(get, trans=0.035):
        vals = np.array([get(s) for s in SEG], dtype=float)
        out = vals[idx].copy()
        for k in range(1, len(SEG)):
            b = bounds[k]
            m = (t >= b - trans / 2) & (t < b + trans / 2)
            w = 0.5 - 0.5 * np.cos(np.pi * (t[m] - (b - trans / 2)) / trans)
            out[m] = vals[k - 1] + (vals[k] - vals[k - 1]) * w
        return out
    return n, t, bounds, track

def resonator(x, f, bw):
    """Time-varying Klatt resonator (unity gain at DC)."""
    y = np.zeros_like(x)
    y1 = y2 = 0.0
    T = 1.0 / SR
    for i in range(len(x)):
        c = -math.exp(-2 * math.pi * bw[i] * T)
        b = 2 * math.exp(-math.pi * bw[i] * T) * math.cos(2 * math.pi * f[i] * T)
        a = 1 - b - c
        v = a * x[i] + b * y1 + c * y2
        y2, y1 = y1, v
        y[i] = v
    return y

def main(path):
    n, t, bounds, track = tracks()
    av = track(lambda s: s[2], 0.03)
    af = track(lambda s: s[3], 0.012)
    Fk = [track(lambda s, j=j: s[4][j]) for j in range(4)]
    Bk = [track(lambda s, j=j: s[5][j]) for j in range(4)]

    # Pitch: rise on "RO", dip on "bo", accent and fall on "SLAM".
    knots_t = [0.0, 0.10, 0.20, 0.33, 0.45, 0.62, 0.72, 0.90, 1.10, 1.30]
    knots_f = [112, 124, 133, 112, 106, 120, 142, 128, 96, 88]
    f0 = np.interp(t, knots_t, knots_f)
    jitter = np.convolve(rng.normal(0, 1, n), np.ones(400) / 400, mode='same')
    f0 = f0 * (1 + 0.012 * jitter) * (1 + 0.004 * np.sin(2 * math.pi * 5.2 * t))

    # Rosenberg glottal flow, differentiated (lip radiation).
    phase = np.cumsum(f0 / SR) % 1.0
    tp, tn = 0.42, 0.17
    flow = np.where(phase < tp, 0.5 * (1 - np.cos(math.pi * phase / tp)),
                    np.where(phase < tp + tn, np.cos(math.pi * (phase - tp) / (2 * tn)), 0.0))
    src = np.diff(flow, prepend=0.0) * 60.0
    breath = rng.normal(0, 1, n) * 0.025 * flow
    src = (src + breath) * av

    v = src
    for j in range(4):
        v = resonator(v, Fk[j], Bk[j])
    v = resonator(v, np.full(n, 3850.0), np.full(n, 300.0))
    # Gentle high-shelf so the voice is not dull.
    v = v + 0.35 * np.diff(v, prepend=0.0) * 8

    # Noise sources with fixed filters: "s" lives above ~4 kHz, the "b" burst lower.
    from scipy.signal import butter, sosfilt
    sib = sosfilt(butter(4, [4200, 9500], 'bandpass', fs=SR, output='sos'), rng.normal(0, 1, n))
    bur = sosfilt(butter(2, [500, 3500], 'bandpass', fs=SR, output='sos'), rng.normal(0, 1, n))
    is_s = track(lambda s: 1.0 if s[0] == 's' else 0.0, 0.03)
    fr = (sib * is_s + bur * (1 - is_s) * 0.6) * af

    out = v / (np.max(np.abs(v)) + 1e-9) + fr / (np.max(np.abs(fr)) + 1e-9) * 0.30
    out *= 0.89 / np.max(np.abs(out))
    fade = int(0.01 * SR)
    out[:fade] *= np.linspace(0, 1, fade)
    out[-fade:] *= np.linspace(1, 0, fade)
    wavfile.write(path, SR, (out * 32767).astype(np.int16))
    print('wrote', path, round(n / SR, 3), 's')

if __name__ == '__main__':
    main(sys.argv[1] if len(sys.argv) > 1 else 'voice.wav')
