#!/usr/bin/env python3
"""Measures the sixty stars as the ear hears them (K-weighting, the loudest second) from sky_test's dump and writes sky_gain.json:
   sky_test DIR; python3 tools/sky_level.py DIR tools/sky_gain.json   (then gen_sky.py again)"""
import json, os, sys
import numpy as np
FS = 44100
def load(p): return np.fromfile(p, '<i4').astype(float)
def loud(x):
    X = np.fft.rfft(x); f = np.fft.rfftfreq(len(x), 1 / FS); s = 1j * f
    w = np.abs(s ** 2 / (s ** 2 + 1j * f * 0 + s * 38 * 2 + 38 ** 2)) * 10 ** (4 / 20 / (1 + (1500 / np.maximum(f, 1)) ** 4))
    y = np.fft.irfft(X * w, len(x)); e = np.convolve(y ** 2, np.ones(FS) / FS, 'valid')[::441]; return np.sqrt(e.max())
if __name__ == '__main__':
    g = json.load(open(sys.argv[2])) if os.path.exists(sys.argv[2]) else {}; dev = []
    want = lambda k: 4200 if 24 <= k < 34 else 3600 if k < 46 else 5200 if k < 52 else 3600       # struck, chords, basses, leads
    for k in range(60):
        l = loud(load('%s/%02d.raw' % (sys.argv[1], k))); dev.append(20 * np.log10(l / want(k))); g[str(k)] = int(min(65535, max(64, round(g.get(str(k), 2048) * want(k) / l))))
    json.dump(g, open(sys.argv[2], 'w')); print('before: %.1f .. %.1f dB from the target' % (min(dev), max(dev)), '; gains', min(g.values()), max(g.values()))
