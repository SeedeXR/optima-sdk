"""Checks the frame choice of view.py on layouts built the way bakeImpostor builds them: python3 test_view.py"""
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
            d = np.array([x, y, z]) / np.linalg.norm([x, y, z])
            views.append({'column': i, 'row': j, 'direction': d.tolist()})
    return {'frames': n, 'layout': 'hemi-octahedral' if hemisphere else 'octahedral', 'views': views}


rng = np.random.default_rng(1)
for hemisphere in (True, False):
    L = layout(8, hemisphere)
    for k, frame in enumerate(L['views']):  # from a frame's own direction, that frame comes first
        chosen = view.nearest_frames(frame['direction'], L)
        assert chosen[0][0] == k and abs(sum(w for _, w in chosen) - 1) < 1e-9 and min(w for _, w in chosen) >= 0, (k, chosen)
    for _ in range(500):  # a small turn of the view changes the weights only a little: no frame jumps in or out
        d = rng.normal(size=3)
        if hemisphere:
            d[1] = abs(d[1])
        d /= np.linalg.norm(d)
        a, b = dict(view.nearest_frames(d, L)), dict(view.nearest_frames(d + rng.normal(size=3) * 1e-4, L))
        assert all(abs(a.get(k, 0) - b.get(k, 0)) < 0.02 for k in set(a) | set(b)), (d, a, b)
# Across the border of the full-sphere grid, the folded cell is another frame, and a neighbour on the sphere.
n, L = 8, layout(8, False)
step = math.radians(2.5 * 180 / n)
for t in range(n):
    for (x, y), (ox, oy) in (((-1, t), (0, t)), ((n, t), (n - 1, t)), ((t, -1), (t, 0)), ((t, n), (t, n - 1))):
        across, inside = view.cell(x, y, n, False), view.cell(ox, oy, n, False)
        a, b = L['views'][across]['direction'], L['views'][inside]['direction']
        assert across != inside and math.acos(min(1.0, float(np.dot(a, b)))) < step, (x, y, ox, oy)
print('view.py: frame choice ok')
