"""Bakes a grip pose into the HP2 hand mesh: fingers and thumb curl around a wand, written as a new PSK.
PSK space of skHarryHandMesh: fingers point -Y, the palm faces +X, the thumb side is +Z, the sleeve runs to +Y.
The game imports it with Y negated: mesh space there is (x, -y, z)."""
import sys, json, numpy as np
from pathlib import Path
HERE = str(Path(__file__).resolve().parent)
sys.path.insert(0, HERE)
import psk

SRC = Path(HERE) / 'skHarryHandMesh.psk'
# Knuckle joints (bones whose rotation bends the finger from there on) of each finger, base to tip.
FINGERS = {'index': [7, 9, 11], 'middle': [31, 33, 35], 'ring': [55, 57, 59], 'little': [79, 81, 83]}
THUMB = [111, 113, 115]


def qmat(x, y, z, w):
    n = np.sqrt(x * x + y * y + z * z + w * w); x, y, z, w = x / n, y / n, z / n, w / n
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def axis_angle(axis, deg):
    a = np.asarray(axis, float); a = a / np.linalg.norm(a); t = np.radians(deg)
    K = np.array([[0, -a[2], a[1]], [a[2], 0, -a[0]], [-a[1], a[0], 0]])
    return np.eye(3) + np.sin(t) * K + (1 - np.cos(t)) * K @ K


def load():
    c = psk.read(SRC)
    bones = c[b'REFSKELT'][2]
    parent = [b[3] for b in bones]
    R, T = [], []
    for i, b in enumerate(bones):
        r = qmat(*b[4:8])
        if i > 0: r = r.T  # PSK child rotations are stored conjugated (checked: points sit on their bones)
        if i == 0: R.append(r); T.append(np.array(b[8:11]))
        else: R.append(R[parent[i]] @ r); T.append(R[parent[i]] @ np.array(b[8:11]) + T[parent[i]])
    return c, parent, np.array(T)


def pose(c, parent, T, joints):
    """joints: {bone: 3x3 rotation about that bone's rest position}. Returns skinned points."""
    n = len(parent)
    DR = [np.eye(3)] * n; DT = [np.zeros(3)] * n
    for i in range(n):
        pr, pt = (DR[parent[i]], DT[parent[i]]) if i else (np.eye(3), np.zeros(3))
        if i in joints:
            r = joints[i]; lt = T[i] - r @ T[i]           # rotate about the rest joint
            pr, pt = pr @ r, pr @ lt + pt
        DR[i], DT[i] = pr, pt
    pts = np.array(c[b'PNTS0000'][2]); out = np.zeros_like(pts); tot = np.zeros(len(pts))
    for w, pi, bi in c[b'RAWWEIGHTS'][2]:
        out[pi] += w * (DR[bi] @ pts[pi] + DT[bi]); tot[pi] += w
    out[tot > 0] /= tot[tot > 0][:, None]
    out[tot == 0] = pts[tot == 0]
    return out


RELAXED = (10, 15, 10)
POSES = {  # mesh name: fingers closed into the fist (the rest stay relaxed), thumb closed over them
    'VRHandWand': ({'index', 'middle', 'ring', 'little'}, True),
    'VRHandOpen': (set(), False),
    'VRHandGrip': ({'middle', 'ring', 'little'}, False),
    'VRHandIndex': ({'index'}, False),
    'VRHandFist': ({'index', 'middle', 'ring', 'little'}, True),
}


def grip(c, parent, T, curl=(70, 95, 65), thumb=(35, 40, 30), closed=None, thumb_closed=True):
    palm = np.array([1.0, 0, 0])  # checked in game: -X bent the fingers backwards
    joints = {}
    for name, chain in FINGERS.items():
        d = T[chain[-1]] - T[chain[0]]
        axis = np.cross(d, palm)
        angles = curl if closed is None or name in closed else RELAXED
        for j, a in zip(chain, angles): joints[j] = axis_angle(axis, a)
    if not thumb_closed: thumb = (10, 10, 10)
    # Thumb: swing across the palm (about the palm normal) at its base, then bend toward the palm.
    td = T[THUMB[-1]] - T[THUMB[0]]
    joints[THUMB[0]] = axis_angle(np.cross(td, palm), thumb[0]) @ axis_angle([1.0, 0, 0], thumb[1])  # swing toward the fingers (-Y)
    for j, a in zip(THUMB[1:], thumb[2:] * 2): joints[j] = axis_angle(np.cross(td, palm), a)
    return pose(c, parent, T, joints)


def render(pts, faces, path, wand=None):
    import matplotlib; matplotlib.use('Agg')
    import matplotlib.pyplot as plt
    from mpl_toolkits.mplot3d.art3d import Poly3DCollection
    faces = faces[(pts[faces][:, :, 1] < 1.5).all(1)]  # hand only: drop the sleeve
    fig = plt.figure(figsize=(18, 7))
    for k, (el, az, title) in enumerate([(0, 0, 'from +X (palm)'), (0, 180, 'from -X (back of hand)'), (90, -90, 'from +Z (thumb side)')]):
        ax = fig.add_subplot(1, 3, k + 1, projection='3d')
        tris = pts[faces]
        ax.add_collection3d(Poly3DCollection(tris, facecolor=(.85, .7, .55), edgecolor=(.3, .2, .1), linewidths=.2, alpha=1))
        if wand is not None: ax.plot(*wand.T, color='k', linewidth=3)
        sel = pts[pts[:, 1] < 2.5]; lo, hi = sel.min(0), sel.max(0); m = (lo + hi) / 2; r = (hi - lo).max() / 2
        ax.set_xlim(m[0] - r, m[0] + r); ax.set_ylim(m[1] - r, m[1] + r); ax.set_zlim(m[2] - r, m[2] + r)
        ax.view_init(el, az); ax.set_title(title); ax.set_xlabel('X'); ax.set_ylabel('Y'); ax.set_zlabel('Z')
    fig.tight_layout(); fig.savefig(path, dpi=90); plt.close(fig)


def faces_of(c):
    wedges = c[b'VTXW0000'][2]
    return np.array([[wedges[f[0]][0], wedges[f[1]][0], wedges[f[2]][0]] for f in c[b'FACE0000'][2]])


if __name__ == '__main__':
    c, parent, T = load()
    faces = faces_of(c)
    if sys.argv[1:] == ['all']:
        # Every pose as Models\<name>.psk for the HP2Controls package, plus a preview.
        for name, (closed, th) in POSES.items():
            c, parent, T = load(); faces = faces_of(c)  # fresh rest pose each time: the write below replaces the points
            pts = grip(c, parent, T, closed=closed, thumb_closed=th)
            render(pts, faces, HERE + '\\' + name + '.png')
            c[b'PNTS0000'] = (c[b'PNTS0000'][0], c[b'PNTS0000'][1], [list(map(float, p)) for p in pts])
            psk.write(Path(HERE).parents[1] / 'HP2Controls' / 'Models' / (name + '.psk'), c)
            print('wrote', name)
        sys.exit()
    arg = sys.argv[1] if len(sys.argv) > 1 else '{}'
    cfg = json.load(open(arg)) if arg.endswith('.json') else json.loads(arg)
    pts = np.array(c[b'PNTS0000'][2]) if cfg.get('rest') else grip(c, parent, T, **cfg.get('grip', {}))
    wand = np.array(cfg['wand']) if 'wand' in cfg else None
    render(pts, faces, HERE + '\\' + cfg.get('out', 'preview.png'), wand)
    if 'psk' in cfg:
        c[b'PNTS0000'] = (c[b'PNTS0000'][0], c[b'PNTS0000'][1], [list(map(float, p)) for p in pts])
        psk.write(cfg['psk'], c)
        print('wrote', cfg['psk'])
