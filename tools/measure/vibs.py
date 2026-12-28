# Vibrato in recorded music: how fast, how wide, how different from note to note, and how it grows inside a note.
#   python3 vibs.py name file file ...
import sys, numpy as np; sys.path.insert(0, __file__.rsplit('/', 1)[0]); from phrases import load, track, SR, H
def study(files, lo=100, hi=1500):
    V = []; G = []
    for f in files:
        x = load(f)
        for k in range(0, max(1, len(x) - 2048), 20 * SR):
            t = track(x[k:k + 20 * SR], lo, hi)
            if t is None: continue
            p, m, lv = t; ok = (m > .85) & np.isfinite(p) & (lv > np.percentile(lv, 98) - 30); a = 0; fr = SR / H
            while a < len(p):
                if not ok[a]: a += 1; continue
                e = a; c = [p[a]]
                while e + 1 < len(p) and ok[e + 1] and abs(p[e + 1] - np.median(c[-60:])) < 1.6: e += 1; c.append(p[e])
                c = np.array(c) * 100
                if len(c) >= int(.8 * fr):
                    L = int(.68 * fr); W = np.hanning(L); row = []
                    for i in range(0, len(c) - L, L // 5):
                        s = c[i:i + L]; u = np.arange(L); s = s - np.polyval(np.polyfit(u, s, 2), u); Z = np.abs(np.fft.rfft(s * W, 2048)) / L * 4; q = np.fft.rfftfreq(2048, 1 / fr); b = (q > 2.6) & (q < 9.5); j = np.flatnonzero(b)[Z[b].argmax()]; row.append((i / fr, q[j], Z[j]))
                    row = np.array(row)
                    if len(row) and row[:, 2].max() > 7: g = row[:, 2] > .5 * row[:, 2].max(); V.append((np.average(row[g, 1], weights=row[g, 2]), row[g, 2].mean(), len(c) / fr))
                    else: V.append((np.nan, 0, len(c) / fr))
                    if len(c) > 1.7 * fr and row[:, 2].max() > 7: r = row[row[:, 0] < 1.2]; G.append(np.interp([0, .25, .5, .75, 1.0], r[:, 0], r[:, 2] / row[:, 2].max()).tolist() + np.interp([0, 1.0], r[:, 0], r[:, 1]).tolist())
                a = e + 1
    return np.array(V), np.array(G)
if __name__ == '__main__':
    V, G = study(sys.argv[2:]); w = V[V[:, 1] > 0]; q = lambda a: '%.1f (%.1f to %.1f)' % (np.median(a), *np.percentile(a, [20, 80]))
    print(f'{sys.argv[1]:12s} {len(V)} long notes, {100 * len(w) // max(1, len(V))}% with vibrato: rate {q(w[:, 0])} Hz, width +-{q(w[:, 1])} cents' + (f'; growing over a second {np.round(np.median(G[:, :5], 0), 2).tolist()}, rate at the start {np.median(G[:, 5]):.1f} later {np.median(G[:, 6]):.1f}' if len(G) > 3 else ''))
