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
    """PNGs as optima writes them (8-bit RGB or RGBA, 8- or 16-bit grey), to floats in [0, 1]."""
    width, height, depth, kind = struct.unpack('>IIBB', data[16:26])
    samples = {6: 4, 2: 3, 0: 1}[kind]
    channels = samples * depth // 8  # bytes a pixel
    chunks, at = [], 8
    while at < len(data):
        length, name = struct.unpack('>I4s', data[at:at + 8])
        if name == b'IDAT':
            chunks.append(data[at + 8:at + 8 + length])
        at += length + 12
    raw = np.frombuffer(zlib.decompress(b''.join(chunks)), np.uint8).reshape(height, width * channels + 1)
    out = np.zeros((height, width * channels), np.int32)
    for y in range(height):
        f, row = raw[y, 0], raw[y, 1:].astype(np.int32)
        up = out[y - 1] if y else np.zeros_like(row)
        if f == 0:
            out[y] = row
        elif f == 2:
            out[y] = (row + up) & 255
        else:  # left, average and Paeth need the pixel to the left: one at a time
            line = np.zeros_like(row)
            for x in range(len(row)):
                a = line[x - channels] if x >= channels else 0
                b = up[x]
                c = up[x - channels] if x >= channels else 0
                if f == 1:
                    p = a
                elif f == 3:
                    p = (a + b) // 2
                else:
                    pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                    p = a if pa <= pb and pa <= pc else (b if pb <= pc else c)
                line[x] = (row[x] + p) & 255
            out[y] = line
    if depth == 16:
        out = out.reshape(height, width * samples, 2)
        return (out[..., 0] * 256 + out[..., 1]).reshape(height, width, samples) / 65535.0
    return out.reshape(height, width, samples) / 255.0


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


def nearest_frames(d, layout):
    """The three frames around direction d, as (index, weight)."""
    n, hemisphere = layout['frames'], layout['layout'] == 'hemi-octahedral'
    u, v = to_square(np.asarray(d, float) / np.linalg.norm(d), hemisphere)
    gx, gy = (u + 1) / 2 * n - 0.5, (v + 1) / 2 * n - 0.5  # in frame centres
    cx, cy = int(np.floor(gx)), int(np.floor(gy))
    fx, fy = gx - cx, gy - cy
    if fx + fy < 1:
        corners = [(cx, cy, 1 - fx - fy), (cx + 1, cy, fx), (cx, cy + 1, fy)]
    else:
        corners = [(cx + 1, cy + 1, fx + fy - 1), (cx + 1, cy, 1 - fy), (cx, cy + 1, 1 - fx)]
    # ponytail: at the border of the grid the nearest frame stands in; the full sphere wraps there, which this ignores.
    return [(min(max(y, 0), n - 1) * n + min(max(x, 0), n - 1), w) for x, y, w in corners]


def render(atlas, layout, d, size=256, depth=None):
    """With `depth`, each frame is read where the view ray meets the surface that frame saw: one step of parallax."""
    d = np.asarray(d, float) / np.linalg.norm(d)
    world_up = np.array([0, 1, 0]) if abs(d[1]) < 0.999 else np.array([0, 0, -1])
    right = np.cross(world_up, d)
    right /= np.linalg.norm(right)
    up = np.cross(d, right)
    frame, gutter = layout['frameSize'], layout['gutter']
    s = (np.arange(size) + 0.5) / size * 2 - 1  # across the picture, in radii
    x, y = np.meshgrid(s, -s)
    points = x[..., None] * right + y[..., None] * up  # around the centre, in the picture's plane
    out = np.zeros((size, size, 4))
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
        out += w * np.where(inside[..., None], atlas[y, x], 0)
    return out


if __name__ == '__main__':
    glb = sys.argv[1]
    layout = json.load(open(glb[:glb.rfind('.')] + '.json'))
    direction = [float(a) for a in sys.argv[2:5]]
    depth = read_png(open(glb[:glb.rfind('.')] + '_depth.png', 'rb').read())
    picture = render(colour_atlas(glb), layout, direction, int(sys.argv[6]) if len(sys.argv) > 6 else 256, depth)
    write_png(sys.argv[5], picture)
