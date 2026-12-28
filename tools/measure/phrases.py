# Cuts the held notes out of recorded music, so that an instrument can be taught from phrases when there are no single notes.
#
#   python3 phrases.py out lowest highest most file file ...        (MIDI notes; most: how many notes to keep)
#
# Writes raw 32-bit float files at 48 kHz for learned.cpp, one note each, named level-note-number.f32 (level 0 soft, 1 medium,
# 2 loud against the player's usual), and prints the lines for its command: every note, and those that begin after a silence,
# which are the only ones whose start can be measured.
import numpy as np, subprocess, sys, os
SR = 48000; N = 2048; H = 256

def load(p):
    r = subprocess.run(['ffmpeg', '-loglevel', 'error', '-i', p, '-ac', '1', '-ar', str(SR), '-f', 'f32le', '-'], capture_output=True).stdout
    return np.frombuffer(r, np.float32).astype(np.float64)

def track(x, lo, hi, n=N, h=H):   # pitch in MIDI notes, how clear it is, level in dB
    i = np.arange(0, len(x) - n, h)
    if len(i) < 8: return None
    w = np.hanning(n); F = np.stack([x[k:k + n] for k in i]); X = np.fft.rfft(F * w, 2 * n); ac = np.fft.irfft(np.abs(X) ** 2)[:, :n]; ww = np.fft.irfft(np.abs(np.fft.rfft(w, 2 * n)) ** 2)[:n]
    ac = ac / (ac[:, :1] + 1e-12) / (ww / ww[0] + 1e-3); a, b = int(SR / hi), min(int(SR / lo) + 1, int(n * .72)); S = ac[:, a:b]; m = S.max(1); f = np.full(len(F), np.nan)
    pk = (S[:, 1:-1] >= S[:, :-2]) & (S[:, 1:-1] >= S[:, 2:]) & (S[:, 1:-1] >= m[:, None] * .93); any_ = pk.any(1); j = pk.argmax(1) + 1
    for k in np.flatnonzero(any_):
        s = S[k]; q = j[k]; d = s[q - 1] - 2 * s[q] + s[q + 1]; f[k] = SR / (a + q + (0.5 * (s[q - 1] - s[q + 1]) / d if d else 0))
    return 69 + 12 * np.log2(f / 440), m, 20 * np.log10(np.sqrt((F ** 2).mean(1)) + 1e-9)

def notes(x, lo, hi, clear=.92, least=.22, wander=.45, part=20 * SR):   # (from, to, pitch, level, begins after a silence)
    if len(x) > 1.5 * part:   # a long piece in parts
        return [(a + k, b + k, *r) for k in range(0, len(x) - N, part) for a, b, *r in notes(x[k:k + part], lo, hi, clear, least, wander)]
    t = track(x, lo, hi)
    if t is None: return []
    p, m, lv = t; top = np.percentile(lv, 98); ok = (m > clear) & np.isfinite(p) & (lv > top - 32); out = []; k = 0; n = len(p)
    while k < n:
        if not ok[k]: k += 1; continue
        e = k; lohi = [p[k], p[k]]   # as long as the pitch stays within a vibrato's width
        while e + 1 < n and ok[e + 1] and max(lohi[1], p[e + 1]) - min(lohi[0], p[e + 1]) < 2 * wander: e += 1; lohi = [min(lohi[0], p[e]), max(lohi[1], p[e])]
        if (e - k) * H / SR >= least:
            a = k; before = lv[max(0, a - 26):max(1, a - 6)]; quiet = len(before) > 10 and before.min() < np.median(lv[k:e]) - 26
            out.append((a * H + (N // 2 if not quiet else 0), e * H + N // 2, float(np.median(p[k:e + 1])), float(np.median(lv[k:e + 1])), bool(quiet)))
        k = e + 1
    return out

if __name__ == '__main__':
    out, lo, hi, most = sys.argv[1], float(sys.argv[2]), float(sys.argv[3]), int(sys.argv[4]); files = sys.argv[5:]; os.makedirs(out, exist_ok=True); all_ = []
    hz = lambda m: 440 * 2 ** ((m - 69) / 12)
    for j, f in enumerate(files):
        x = load(f)
        for a, b, p, l, q in notes(x, hz(lo - 1), hz(hi + 1)):
            if lo - .5 <= p <= hi + .5: all_.append((j, a, b, p, l, q))
    P = np.array([n[3] for n in all_]); L = np.array([n[4] for n in all_])
    # loudness against what is usual at that height
    c = np.polyfit(P, L, 1) if len(P) > 20 else [0, L.mean()]; R = L - np.polyval(c, P); q1, q2 = np.percentile(R, [28, 72])
    span = np.percentile(R, 95) - np.percentile(R, 5); told = span >= 9   # somebody who plays evenly has no soft and loud notes to tell apart
    lev = np.where(R < q1, 0, np.where(R > q2, 2, 1)) if told else np.ones(len(R), int)
    # evenly over height and loudness, the longest first
    cells = {}
    for i, n in enumerate(all_): cells.setdefault((int(round(n[3] / 2)), int(lev[i])), []).append(i)
    for v in cells.values(): v.sort(key=lambda i: -(min(1.2, (all_[i][2] - all_[i][1]) / SR) + .4 * all_[i][5]))
    pick = []; r = 0
    while len(pick) < most and any(len(v) > r for v in cells.values()): pick += [v[r] for v in cells.values() if len(v) > r]; r += 1
    pick = pick[:most]; cache = {}; A = []; S = []
    for i in pick:
        j, a, b, p, l, q = all_[i]
        if j not in cache: cache = {j: load(files[j])}
        x = cache[j]; pre = int(.05 * SR) if q else 0; y = x[max(0, a - pre):min(b, a + int(2.5 * SR))].copy(); g = int(.004 * SR); y[:g] *= np.linspace(0, 1, g); y[-g:] *= np.linspace(1, 0, g)
        y = np.r_[np.zeros(int(.06 * SR)), y, np.zeros(int(.12 * SR))]; n = f'{out}/{lev[i]}-{p:.1f}-{i}.f32'; y.astype(np.float32).tofile(n); A.append(f'{lev[i]}:{n}' if told else n)
        if q: S.append(A[-1])
    open(f'{out}/all.txt', 'w').write('\n'.join(A)); open(f'{out}/starts.txt', 'w').write('\n'.join(S))
    print(f'{out}: {len(all_)} notes found, {len(pick)} kept, {len(S)} with their beginning, {P.min():.0f} to {P.max():.0f}, loudness {span:.0f} dB')
