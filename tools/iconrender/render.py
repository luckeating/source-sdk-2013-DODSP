# Offline icon renderer: draws an item's model (SSE NIF) as a Diablo-style inventory icon (transparent PNG).
# usage: render.py <out.png> <nif> [--weapon] ; textures are looked up under the staged texture roots.
import sys, os, numpy as np
from PIL import Image
sys.path.insert(0, os.path.dirname(__file__))
from nifread import shapes

TEX_ROOTS = ['/mnt/user-data/uploads/textures--Might and Magic', '/mnt/user-data/uploads/textures']
_texcache = {}

def ci_path(root, rel):
    """Case-insensitive join (Windows paths, Linux disk)."""
    cur = root
    for part in [x for x in rel.split('/') if x]:
        if not os.path.isdir(cur):
            return None
        hit = [n for n in os.listdir(cur) if n.lower() == part.lower()]
        if not hit:
            return None
        cur = os.path.join(cur, hit[0])
    return cur if os.path.isfile(cur) else None

def load_tex(path):
    if not path:
        return None
    p = path.replace('\\', '/').lower()
    if p.startswith('data/'):
        p = p[5:]
    if p.startswith('textures/'):
        p = p[9:]
    for root in TEX_ROOTS:
        for rel in (p, p.replace('might and magic/', '', 1)):
            full = ci_path(root, rel)
            if full:
                if full not in _texcache:
                    _texcache[full] = np.asarray(Image.open(full).convert('RGBA')).astype(np.float32) / 255.0
                return _texcache[full]
    print('  texture not found:', path)
    return None

def rot(axis, deg):
    a = np.radians(deg); c, s = np.cos(a), np.sin(a)
    if axis == 'z': return np.array([[c, -s, 0], [s, c, 0], [0, 0, 1]], np.float32)
    if axis == 'x': return np.array([[1, 0, 0], [0, c, -s], [0, s, c]], np.float32)
    return np.array([[c, 0, s], [0, 1, 0], [-s, 0, c]], np.float32)

def render(nif, out, weapon=False, size=256, ss=3, pair=False):
    parts = [s for s in shapes(nif) if s['pos'] is not None and len(s['tris'])
             and 'blood' not in s['name'].lower() and s['name'] not in ('Scb',)]
    if pair:
        # Gloves/boots modelled where the hands/feet are (arms out): pull the left and right piece together.
        allp = np.concatenate([p['pos'] for p in parts])
        L, R = allp[allp[:, 0] < 0], allp[allp[:, 0] >= 0]
        if len(L) and len(R):
            wl, wr = np.ptp(L[:, 0]), np.ptp(R[:, 0])
            gap = 0.08 * max(wl, wr)
            dl = (-gap / 2) - L[:, 0].max()   # move the left piece so its right edge sits just left of 0
            dr = (gap / 2) - R[:, 0].min()
            for p in parts:
                q = p['pos'].copy()
                q[q[:, 0] < 0, 0] += dl
                q[q[:, 0] >= 0, 0] += dr
                p['pos'] = q
    if not parts:
        raise SystemExit('no drawable shapes in ' + nif)
    P = np.concatenate([p['pos'] for p in parts])
    if weapon:
        # Weapons: the farthest point from the grip (the model origin) points up; blade flat to the camera.
        far = P[np.argmax(np.linalg.norm(P, axis=1))]
        up = far / np.linalg.norm(far)
        # build a basis with `up` -> +Z
        a = np.array([1, 0, 0], np.float32) if abs(up[0]) < .9 else np.array([0, 1, 0], np.float32)
        x = np.cross(a, up); x /= np.linalg.norm(x); y = np.cross(up, x)
        B = np.stack([x, y, up])  # rows: new axes
        # the flat side of the blade faces the camera: smallest spread along the new y
        Q = P @ B.T
        if np.ptp(Q[:, 0]) < np.ptp(Q[:, 1]):
            B = np.stack([y, -x, up])
        V = rot('z', 0) @ rot('x', 0)
        M = V @ B
        cam_dir = np.array([0, -1, 0], np.float32)
    else:
        # Worn pieces face +Y (Skyrim actors look along +Y): view them from the front, a little turned and from above.
        M = rot('x', -12) @ rot('z', 200)
        cam_dir = np.array([0, -1, 0], np.float32)
    W = size * ss
    def project(pts):
        q = pts @ M.T
        return q
    allq = project(P)
    lo, hi = allq.min(0), allq.max(0)
    span = max(hi[0] - lo[0], hi[2] - lo[2]) * 1.06
    cx, cz = (lo[0] + hi[0]) / 2, (lo[2] + hi[2]) / 2
    img = np.zeros((W, W, 4), np.float32)
    zbuf = np.full((W, W), np.inf, np.float32)
    light = np.array([-0.45, -0.75, 0.5], np.float32); light /= np.linalg.norm(light)
    for p in parts:
        q = project(p['pos'])
        sx = ((q[:, 0] - cx) / span + 0.5) * W
        sy = (0.5 - (q[:, 2] - cz) / span) * W
        depth = q[:, 1]  # camera looks along +y in view space (toward -Y world after the turn)
        N = p['nrm'] @ M.T if p['nrm'] is not None else None
        tex = load_tex(p['tex'])
        uv = p['uv']
        for t in p['tris']:
            x0, x1, x2 = sx[t]; y0, y1, y2 = sy[t]
            minx, maxx = int(max(0, np.floor(min(x0, x1, x2)))), int(min(W - 1, np.ceil(max(x0, x1, x2))))
            miny, maxy = int(max(0, np.floor(min(y0, y1, y2)))), int(min(W - 1, np.ceil(max(y0, y1, y2))))
            if maxx < minx or maxy < miny:
                continue
            den = (y1 - y2) * (x0 - x2) + (x2 - x1) * (y0 - y2)
            if abs(den) < 1e-9:
                continue
            gx, gy = np.meshgrid(np.arange(minx, maxx + 1) + .5, np.arange(miny, maxy + 1) + .5)
            w0 = ((y1 - y2) * (gx - x2) + (x2 - x1) * (gy - y2)) / den
            w1 = ((y2 - y0) * (gx - x2) + (x0 - x2) * (gy - y2)) / den
            w2 = 1 - w0 - w1
            inside = (w0 >= 0) & (w1 >= 0) & (w2 >= 0)
            if not inside.any():
                continue
            d = w0 * depth[t[0]] + w1 * depth[t[1]] + w2 * depth[t[2]]
            ys, xs = np.nonzero(inside)
            ys2, xs2 = ys + miny, xs + minx
            dd = d[ys, xs]
            closer = dd < zbuf[ys2, xs2]
            if not closer.any():
                continue
            ys, xs, ys2, xs2, dd = ys[closer], xs[closer], ys2[closer], xs2[closer], dd[closer]
            a0, a1, a2 = w0[ys, xs], w1[ys, xs], w2[ys, xs]
            col = np.ones((len(ys), 4), np.float32) * np.array([.6, .6, .62, 1], np.float32)
            if tex is not None and uv is not None:
                u = a0 * uv[t[0], 0] + a1 * uv[t[1], 0] + a2 * uv[t[2], 0]
                v = a0 * uv[t[0], 1] + a1 * uv[t[1], 1] + a2 * uv[t[2], 1]
                th, tw = tex.shape[:2]
                ui = (np.mod(u, 1.0) * tw).astype(int).clip(0, tw - 1)
                vi = (np.mod(v, 1.0) * th).astype(int).clip(0, th - 1)
                col = tex[vi, ui].copy()
                if p['alpha']:
                    keep = col[:, 3] > 0.5
                    ys, xs, ys2, xs2, dd, a0, a1, a2, col = ys[keep], xs[keep], ys2[keep], xs2[keep], dd[keep], a0[keep], a1[keep], a2[keep], col[keep]
                col[:, 3] = 1
            if N is not None:
                n = a0[:, None] * N[t[0]] + a1[:, None] * N[t[1]] + a2[:, None] * N[t[2]]
                n /= np.linalg.norm(n, axis=1, keepdims=True) + 1e-6
                # the light in view space: from the upper left, in front
                lam = np.abs(n @ np.array([-0.45, -0.8, 0.45], np.float32) / 1.0)
                shade = 0.38 + 0.85 * lam
                col[:, :3] = np.clip(col[:, :3] * shade[:, None], 0, 1)
            zbuf[ys2, xs2] = dd
            img[ys2, xs2] = col
    im = Image.fromarray((img * 255).astype(np.uint8), 'RGBA').resize((size, size), Image.LANCZOS)
    bb = im.getbbox()
    if bb:
        im = im.crop(bb)
    im.save(out)
    return im.size

if __name__ == '__main__':
    out, nif = sys.argv[1], sys.argv[2]
    print(render(nif, out, weapon='--weapon' in sys.argv, pair='--pair' in sys.argv))
