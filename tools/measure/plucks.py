# Cuts single plucked notes out of recorded music: from the pluck to the next one, if there is time enough to hear it ring.
#   python3 plucks.py out lowest highest most least file ...      (MIDI notes, how many, seconds)
import sys, os, numpy as np; sys.path.insert(0, __file__.rsplit('/', 1)[0]); from phrases import load, track, SR
def onsets(x):
    n, h = 512, 128; i = np.arange(0, len(x) - n, h); X = np.abs(np.fft.rfft(np.stack([x[k:k + n] for k in i]) * np.hanning(n), axis=1)); L = np.log1p(200 * X / X.max()); fl = np.maximum(0, L[3:] - L[:-3]).sum(1); fl = np.r_[0, 0, 0, fl]
    m = np.array([np.median(fl[max(0, k - 60):k + 60]) for k in range(len(fl))]); on = [k for k in range(2, len(fl) - 2) if fl[k] == fl[max(0, k - 8):k + 9].max() and fl[k] > 2.2 * m[k] + .04 * fl.max()]; return [k * h + n // 2 for k in on]
if __name__ == '__main__':
    out, lo, hi, most, least = sys.argv[1], float(sys.argv[2]), float(sys.argv[3]), int(sys.argv[4]), float(sys.argv[5]); os.makedirs(out, exist_ok=True); R = []; hz = lambda m: 440 * 2 ** ((m - 69) / 12)
    for j, f in enumerate(sys.argv[6:]):
        x = load(f)
        if len(x) < SR // 2: continue
        o = onsets(x) + [len(x)]
        for a, b in zip(o[:-1], o[1:]):
            if b - a < least * SR: continue
            y = x[max(0, a - 480):min(b - 700, a + int(5 * SR))]; t = track(y, hz(lo - 1), hz(hi + 1), n=4096 if lo < 50 else 2048)
            if t is None: continue
            p, m, lv = t; k = slice(4, max(8, min(len(p), 60))); q = np.nanmedian(p[k]); good = np.nanmean(m[k]); still = np.nanmean(np.abs(p[k] - q) < .3)
            if good > .93 and still > .85 and lo <= q <= hi: R.append((q, good, (b - a) / SR, lv[k].max(), y, j))
    R.sort(key=lambda r: -min(r[2], 2.5) * r[1]); keep = {}; pick = []
    for r in R:
        c = int(round(r[0] / 2))
        if keep.get(c, 0) < most // 12 + 1: keep[c] = keep.get(c, 0) + 1; pick.append(r)
    A = []
    for i, r in enumerate(pick[:most]):
        y = r[4].copy(); g = 500; y[:100] *= np.linspace(0, 1, 100); y[-g:] *= np.linspace(1, 0, g); n = f'{out}/{r[0]:.1f}-{i}.f32'; np.r_[np.zeros(3000), y, np.zeros(6000)].astype(np.float32).tofile(n); A.append(n)
    open(out + '/all.txt', 'w').write('\n'.join(A)); print(f'{out}: {len(R)} plucks, {len(A)} kept, {min(r[0] for r in R):.0f} to {max(r[0] for r in R):.0f}, length {np.median([r[2] for r in pick]):.1f} s')
