"""How a runtime shows an impostor from `optima impostor`: the three frames nearest to the view, blended.

    python3 view.py tree.glb x y z out.png [size]

renders the impostor in `tree.glb` (with `tree.json` and `tree_depth.png` beside it) as seen from direction (x, y, z), orthographic, in the
model's own space (+Y up), as a picture of `size` pixels (default 256). It needs numpy only, and it is a reference for
a shader, not a fast way to draw: a shader does the same per pixel, with the frame weights computed once per quad.
"""
import json
import struct
import sys
import zlib

import numpy as np


def read_png(data):
    """PNGs as optima writes them (8-bit RGB or RGBA, 8- or 16-bit grey, every row with the Sub filter), to floats in [0, 1]."""
    width, height, depth, kind = struct.unpack('>IIBB', data[16:26])
    samples = {6: 4, 2: 3, 0: 1}[kind]
    size = samples * depth // 8  # bytes a pixel
    chunks, at = [], 8
    while at < len(data):
        length, name = struct.unpack('>I4s', data[at:at + 8])
        if name == b'IDAT':
            chunks.append(data[at + 8:at + 8 + length])
        at += length + 12
    raw = np.frombuffer(zlib.decompress(b''.join(chunks)), np.uint8).reshape(height, width * size + 1)
    assert (raw[:, 0] == 1).all(), 'only the Sub filter, as optima writes'
    out = (np.cumsum(raw[:, 1:].reshape(height, width, size).astype(np.int64), axis=1) & 255)
    if depth == 16:
        out = out.reshape(height, width, samples, 2)
        out = out[..., 0] * 256 + out[..., 1]
    return out.reshape(height, width, samples) / (65535.0 if depth == 16 else 255.0)


def write_png(path, rgba):
    data = (np.clip(rgba, 0, 1) * 255 + 0.5).astype(np.uint8)
    h, w = data.shape[:2]
    rows = b''.join(b'\0' + data[y].tobytes() for y in range(h))

    def chunk(name, body):
        return struct.pack('>I', len(body)) + name + body + struct.pack('>I', zlib.crc32(name + body))
    with open(path, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 6, 0, 0, 0))
                + chunk(b'IDAT', zlib.compress(rows)) + chunk(b'IEND', b''))


def colour_atlas(glb):
    data = open(glb, 'rb').read()
    length = struct.unpack('<I', data[12:16])[0]
    gltf, binary = json.loads(data[20:20 + length]), data[20 + length + 8:]
    view = gltf['bufferViews'][gltf['images'][0]['bufferView']]
    start = view.get('byteOffset', 0)
    return read_png(binary[start:start + view['byteLength']])


def to_square(d, hemisphere):
    """A direction to (u, v) in [-1, 1]: the octahedral mapping the description states."""
    p = d / np.abs(d).sum()
    if hemisphere:
        return p[0] + p[2], p[0] - p[2]
    if p[1] >= 0:
        return p[0], p[2]
    return (1 - abs(p[2])) * np.sign(p[0] or 1), (1 - abs(p[0])) * np.sign(p[2] or 1)


def cell(x, y, n, hemisphere):
    """The frame of grid cell (x, y), also one step outside the grid: the full sphere folds across its border, the upper
    half stops at the horizon."""
    if not hemisphere:
        if x < 0 or x >= n:
            x, y = (0 if x < 0 else n - 1), n - 1 - y
        if y < 0 or y >= n:
            x, y = n - 1 - x, (0 if y < 0 else n - 1)
    return min(max(y, 0), n - 1) * n + min(max(x, 0), n - 1)


def nearest_frames(d, layout):
    """The three frames nearest to direction d by angle, among the 3 x 3 cells around it, as (index, weight). Each weighs
    the square of how much nearer it is than the fourth, so a frame comes and goes with weight 0 and nothing jumps as the
    view turns. Nearest by angle, not by place in the grid, which the mapping stretches away from the pole: on a long body
    with thin fins the silhouette came 0.015 closer on average and 0.08 at worst; on a tree it stayed the same."""
    n, hemisphere = layout['frames'], layout['layout'] == 'hemi-octahedral'
    d = np.asarray(d, float) / np.linalg.norm(d)
    u, v = to_square(d, hemisphere)
    x, y = int(np.round((u + 1) / 2 * n - 0.5)), int(np.round((v + 1) / 2 * n - 0.5))
    near = sorted({cell(x + i, y + j, n, hemisphere) for i in (-1, 0, 1) for j in (-1, 0, 1)}, key=lambda k: -np.dot(layout['views'][k]['direction'], d))
    c = [np.dot(layout['views'][k]['direction'], d) for k in near[:4]]
    w = np.array([c[k] - c[3] for k in range(3)]) ** 2
    w = w / w.sum() if w.sum() > 0 else np.array([1.0, 0, 0])
    return list(zip(near[:3], w))


def render(atlas, layout, d, size=256, depth=None):
    """With `depth`, each frame is read where the view ray meets the surface that frame saw: one step of parallax.
    Blends as a GPU does: colours in linear light, weighted by alpha (premultiplied), back to sRGB at the end."""
    d = np.asarray(d, float) / np.linalg.norm(d)
    world_up = np.array([0, 1, 0]) if abs(d[1]) < 0.999 else np.array([0, 0, -1])
    right = np.cross(world_up, d)
    right /= np.linalg.norm(right)
    up = np.cross(d, right)
    frame, gutter = layout['frameSize'], layout['gutter']
    s = (np.arange(size) + 0.5) / size * 2 - 1  # across the picture, in radii
    x, y = np.meshgrid(s, -s)
    points = x[..., None] * right + y[..., None] * up  # around the centre, in the picture's plane
    colour, alpha = np.zeros((size, size, 3)), np.zeros((size, size))
    for k, w in nearest_frames(d, layout):
        view = layout['views'][k]
        fd, fu = np.array(view['direction']), np.array(view['up'])
        fr = np.cross(fu, fd)
        def pixel(p):
            px = view['column'] * frame + gutter + (p @ fr + 1) / 2 * (frame - 2 * gutter)
            py = view['row'] * frame + gutter + (1 - p @ fu) / 2 * (frame - 2 * gutter)
            inside = (p @ fr >= -1) & (p @ fr <= 1) & (p @ fu >= -1) & (p @ fu <= 1)
            return np.clip(py.astype(int), 0, atlas.shape[0] - 1), np.clip(px.astype(int), 0, atlas.shape[1] - 1), inside
        at = points
        if depth is not None:  # move along the view ray to the depth this frame saw there, where it saw anything
            y, x, inside = pixel(points)
            seen = inside & (atlas[y, x, 3] > 0.5)
            ahead = np.where(seen, (depth[y, x, 0] - 0.5) * 2, points @ fd)  # along the frame's direction, in radii
            at = points + d * ((ahead - points @ fd) / max(d @ fd, 0.1))[..., None]
        y, x, inside = pixel(at)
        a = w * np.where(inside, atlas[y, x, 3], 0)
        colour += a[..., None] * np.where(atlas[y, x, :3] <= 0.04045, atlas[y, x, :3] / 12.92, ((atlas[y, x, :3] + 0.055) / 1.055) ** 2.4)
        alpha += a
    colour /= np.maximum(alpha, 1e-6)[..., None]
    colour = np.where(colour <= 0.0031308, colour * 12.92, 1.055 * colour ** (1 / 2.4) - 0.055)
    return np.dstack([colour, alpha])


if __name__ == '__main__':
    glb = sys.argv[1]
    layout = json.load(open(glb[:glb.rfind('.')] + '.json'))
    direction = [float(a) for a in sys.argv[2:5]]
    depth = read_png(open(glb[:glb.rfind('.')] + '_depth.png', 'rb').read())
    picture = render(colour_atlas(glb), layout, direction, int(sys.argv[6]) if len(sys.argv) > 6 else 256, depth)
    write_png(sys.argv[5], picture)
