"""Checks the frame choice of view.py against all frames, on layouts built as bakeImpostor builds them:
uv run --no-project --with numpy python test_view.py"""
import math
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import view  # noqa: E402


def layout(n, hemisphere):
    views = []
    for j in range(n):
        for i in range(n):
            u, v = (i + 0.5) / n * 2 - 1, (j + 0.5) / n * 2 - 1
            x, z = ((u + v) / 2, (u - v) / 2) if hemisphere else (u, v)
            y = 1 - abs(x) - abs(z)
            if y < 0:
                x, z = (1 - abs(z)) * math.copysign(1, x), (1 - abs(x)) * math.copysign(1, z)
            views.append({'direction': (np.array([x, y, z]) / np.linalg.norm([x, y, z])).tolist()})
    return {'frames': n, 'layout': 'hemi-octahedral' if hemisphere else 'octahedral', 'views': views}


rng = np.random.default_rng(1)
axes = [np.array(a, float) for a in ((1, 0, 0), (-1, 0, 0), (0, 0, 1), (0, 0, -1), (1, 0, 1), (-1, 0, 1), (0, 1, 0), (0, 1, 1e-6), (0, -1, 0))]
for n in (2, 5, 8, 12):
    for hemisphere in (True, False):
        L = layout(n, hemisphere)
        D = np.array([f['direction'] for f in L['views']])
        for k in range(2000 + len(axes)):
            d = axes[k - 2000] if k >= 2000 else rng.normal(size=3)
            d = d / np.linalg.norm(d)
            chosen = view.nearest_frames(d, L)
            if hemisphere and d[1] < 0:  # from below, as from the horizon
                d = np.array([d[0], 0, d[2]]) / np.hypot(d[0], d[2]) if np.hypot(d[0], d[2]) > 0 else np.array([0.0, 0, 1])
            best = np.sort(D @ d)[::-1][:4]  # the four nearest of all frames
            got = [float(D[f] @ d) for f, _ in chosen]
            assert np.allclose(got, best[:3], atol=1e-12), (n, hemisphere, d, got, best)
            want = (best[:3] - best[3]) ** 2
            want = want / want.sum() if want.sum() > 0 else np.array([1.0, 0, 0])
            assert np.allclose([w for _, w in chosen], want, atol=1e-9), (n, hemisphere, d, chosen, want)
print('view.py: frame choice ok')
