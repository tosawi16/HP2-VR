"""Builds the VR hands from Harry's own hand mesh: HP2Controls/Models/VRHand.psk (hand, 16 bones), VRHand.psa (its poses)
and VRSleeve.psk (the robe's sleeve, a mesh of its own so it can follow the forearm while the hand turns).

Needs skHarryHandMesh.psk next to this file: UCC batchexport HPModels.u SkeletalMesh psk <folder>
Run: python pose.py            (numpy only)

Spaces: the game imports a PSK with Y negated; everything here is in that mesh space. The hand is written in the
controller's own frame (X where the controller points, Y right, Z up), so VRLink only has to put it on the controller."""
import numpy as np
from pathlib import Path
import psk

HERE = Path(__file__).resolve().parent
FLIP = np.array([1, -1, 1.0])
# Joints of each finger, base to tip, and a bone at its end (bone numbers of skHarryHandMesh).
CHAIN = {'index': (7, 9, 11, 13), 'middle': (31, 33, 35, 37), 'ring': (55, 57, 59, 61), 'little': (79, 81, 83, 85),
         'thumb': (111, 113, 115, 116)}
WRIST = 2

# Degrees. Fingers: bend of the three joints towards the palm, then the finger turned sideways towards the thumb.
# Thumb: base joint about the hand's forward, thumbward and palm axes, then the bend of its two outer joints.
OPEN = dict(index=(6, 14, 8, -3), middle=(12, 18, 10, 0), ring=(17, 22, 12, 3), little=(22, 24, 14, 6), thumb=(12, 0, -8, 4, 4))
FIST = dict(index=(76, 92, 48, 4), middle=(80, 92, 50, -2), ring=(80, 92, 48, -6), little=(76, 88, 46, -15), thumb=(55, 15, -38, 25, 30))
GRIP = dict(FIST, index=(4, 10, 8, 0), thumb=(45, 12, -32, 22, 25))      # pointing
PINCH = dict(OPEN, index=(52, 46, 28, 4), thumb=(50, 8, -22, 14, 14))
# The wand hold, fitted by a search: the index lies along the wand, the thumb against it, the others close over the handle.
WAND = dict(index=(0.1, 6, 2.1, 13.1), middle=(60.5, 69.1, 32.1, 1.7), ring=(71.4, 69.9, 39.9, -4), little=(86.2, 58.4, 29.3, -23),
            thumb=(20.3, 0, -36.4, 4.3, 7.9))
# The wand in the hand frame: a point on its axis, its direction (degrees from the hand's forward to the thumb side, and
# out of the palm), how far its handle reaches behind that point, and its thickness against WandMesh (VRLink.PostBeginPlay).
WAND_AT, WAND_SIDE, WAND_UP, WAND_BACK, WAND_THIN = np.array([4.8, 1.2, 1.5]), 34.0, 8.0, 2.6, .72
# The controller's own frame starts at its front; the fist is 10.2 cm behind (SteamVR's openxr_grip for Touch, Index and
# others: 9.9 to 10.3 cm; 1 m = 60 units). The wand lies on the line the controller points along, as it always did, and
# its handle ends WAND_X - WAND_BACK = 8.5 units behind the controller's origin (VRLink.UpdateView).
WAND_X = -5.9
# How much fuller than Harry's own: the whole hand, the palm (breadth, depth), the wrist on top of that, the fingers and
# the thumb (sideways, up).
SIZE, PALM, WRISTS, FINGER, THUMB = 1.12, (1.2, 1.45), (1.12, 1.25), (1.18, 1.35), (1.15, 1.4)
# The forearm's outline: distance ahead of the wrist joint, thickness against the wrist.
FOREARM = (1.35, 0), (1.17, .5), (.77, .82), (.35, .966), (0, 1), (-3, 1)
STEPS = 9      # rows and frames per row (VRLink.ApplyHandPose)

def unit(v): return v / (np.linalg.norm(v) or 1)


def turn(axis, deg):
    """Rotation by the right-hand rule in plain x, y, z numbers."""
    x, y, z = unit(np.asarray(axis, float)); c, s = np.cos(np.radians(deg)), np.sin(np.radians(deg))
    K = np.array([[0, -z, y], [z, 0, -x], [-y, x, 0]])
    return np.eye(3) + s * K + (1 - c) * K @ K


def qmat(x, y, z, w):
    n = np.sqrt(x * x + y * y + z * z + w * w); x, y, z, w = x / n, y / n, z / n, w / n
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def quat(m):
    w = np.sqrt(max(0, 1 + m[0, 0] + m[1, 1] + m[2, 2])) / 2      # joints bend well under 180 degrees, so w > 0
    return [(m[2, 1] - m[1, 2]) / (4 * w), (m[0, 2] - m[2, 0]) / (4 * w), (m[1, 0] - m[0, 1]) / (4 * w), w]


def rounder(P, w, faces, uv, swell=.6):
    """One step of Loop subdivision: four faces for each, corners rounded, weights spread the same way."""
    n = len(P); edge = {}
    for t in faces:
        for i in range(3): edge.setdefault(tuple(sorted((t[i], t[(i + 1) % 3]))), []).append(t[(i + 2) % 3])
    near, rim = [set() for _ in P], [set() for _ in P]
    for (a, b), across in edge.items():
        near[a].add(b); near[b].add(a)
        if len(across) == 1: rim[a].add(b); rim[b].add(a)
    S = np.zeros((n + len(edge), n)); number = {e: n + k for k, e in enumerate(edge)}
    for i in range(n):
        q = list(rim[i] or near[i]); b = .25 / len(q) if rim[i] else 3 / 16 if len(q) == 3 else 3 / (8 * len(q))
        S[i, q] = b; S[i, i] = 1 - b * len(q)
    for (a, b), across in edge.items():
        S[number[a, b], [a, b]] = 3 / 8 if len(across) == 2 else .5
        if len(across) == 2:
            for o in across: S[number[a, b], o] += 1 / 8
    P = P + (P - S[:n] @ P) * swell                # rounding thins the fingers, so the corners go out first
    nf, nu = [], []
    for t, u in zip(faces, uv):
        m = [number[tuple(sorted((t[i], t[(i + 1) % 3])))] for i in range(3)]; v = [(u[i] + u[(i + 1) % 3]) / 2 for i in range(3)]
        nf += [(t[0], m[0], m[2]), (m[0], t[1], m[1]), (m[2], m[1], t[2]), m]
        nu += [(u[0], v[0], v[2]), (v[0], u[1], v[1]), (v[2], v[1], u[2]), v]
    return S @ P, S @ w, np.array(nf), np.array(nu)

class Hand:
    def __init__(s, src=HERE / 'skHarryHandMesh.psk'):
        s.c = c = psk.read(src)
        bones = c[b'REFSKELT'][2]; R, T = [], []
        for i, b in enumerate(bones):
            r = qmat(*b[4:8])
            if i: R.append(R[b[3]] @ r.T); T.append(R[b[3]] @ np.array(b[8:11]) + T[b[3]])   # child turns are stored conjugated
            else: R.append(r); T.append(np.array(b[8:11]))
        T = np.array(T) * FLIP; s.parent = [b[3] for b in bones]
        s.pts = np.array(c[b'PNTS0000'][2]) * FLIP; s.wrist = T[WRIST]
        # The hand's frame: X to the knuckles, Y to the thumb side, Z out of the palm.
        kn = [T[CHAIN[k][0]] for k in ('index', 'middle', 'ring', 'little')]
        f = unit(np.mean(kn, 0) - s.wrist); a = kn[0] - kn[3]; a = unit(a - f * (a @ f)); n = np.cross(f, a)
        n = n if (T[37] - T[31]) @ n > 0 else -n
        s.frame = np.stack([f, a, n]); s.H = (s.pts - s.wrist) @ s.frame.T; s.J = (T - s.wrist) @ s.frame.T
        # Every point's weight on the 16 bones kept: those of the joints that move, each with all it carried.
        s.keep = [None] + [(k, i) for k in CHAIN for i in range(3)]
        owner = []
        for i in range(len(bones)):
            j = i
            while j and not any(j in ch[:3] for ch in CHAIN.values()): j = s.parent[j]
            owner.append(next((1 + 3 * a + ch.index(j) for a, ch in enumerate(CHAIN.values()) if j in ch[:3]), 0))
        s.w = np.zeros((len(s.pts), len(s.keep)))
        for w, p, b in c[b'RAWWEIGHTS'][2]: s.w[p, owner[b]] += w
        s.w /= s.w.sum(1)[:, None]
        s.up = [0] + [0 if i == 0 else 3 * a + i for a in range(5) for i in range(3)]        # parent of each kept bone
        s.at = np.array([[0, 0, 0]] + [s.J[CHAIN[k][i]] for k, i in s.keep[1:]])
        w = c[b'VTXW0000'][2]; s.faces = np.array([[w[i][0] for i in t[:3]] for t in c[b'FACE0000'][2]])
        s.uv = np.array([[w[i][2:4] for i in t[:3]] for t in c[b'FACE0000'][2]])
        # The mesh is three loose pieces: sleeve, hand, and a shirt cuff that is left out.
        lab = np.arange(len(s.pts))
        while True:
            new = lab.copy()
            for t in s.faces: new[t] = new[t].min()
            if (new == lab).all(): break
            lab = new
        size = np.array([(lab == l).sum() for l in lab])
        own = size[s.faces[:, 0]] == 59; s.sleeve = (s.faces[own], s.uv[own])
        ids = np.where(size == 151)[0]; own = size[s.faces[:, 0]] == 151
        assert len(s.sleeve[0]) and len(ids), 'not the hand mesh this was made for'
        s.H, s.w, s.faces, s.uv = rounder(s.H[ids], s.w[ids], np.searchsorted(ids, s.faces[own]), s.uv[own])
        s.fuller()

    def fuller(s):
        """Harry's hand is a slim child's, drawn for a camera behind him; up close it looks starved. Every bone keeps its own
        thickness: the palm grows to a real hand's breadth and depth, the fingers get rounder, all of it SIZE longer."""
        new = {0: np.zeros(3)}; grow = [np.diag([SIZE, SIZE * PALM[0], SIZE * PALM[1]])]
        for n, (k, i) in enumerate(s.keep[1:], 1):
            ch = CHAIN[k]; d = unit(s.J[ch[i + 1]] - s.J[ch[i]]); side = unit(np.cross([0, 0, 1.0], d)); up = np.cross(d, side)
            f = THUMB if k == 'thumb' else FINGER
            grow.append(SIZE * (np.outer(d, d) + f[0] * np.outer(side, side) + f[1] * np.outer(up, up)))
            new[n] = grow[0] @ s.J[ch[0]] if i == 0 else new[n - 1] + SIZE * (s.J[ch[i]] - s.J[ch[i - 1]])
        ends = {k: new[3 * a + 3] + SIZE * (s.J[ch[3]] - s.J[ch[2]]) for a, (k, ch) in enumerate(CHAIN.items())}
        s.H = sum(s.w[:, n, None] * ((s.H - s.at[n]) @ grow[n].T + new[n]) for n in range(16))
        for n, (k, i) in enumerate(s.keep[1:], 1): s.J[CHAIN[k][i]] = new[n]
        for k, v in ends.items(): s.J[CHAIN[k][3]] = v
        s.at = np.array([new[n] for n in range(16)])
        # The wrist, thicker still. Its open end is kept for the forearm (sleeve()) and then goes down into it.
        e = s.H[:, 0] < 1.2; s.mid = (s.H[e].max(0) + s.H[e].min(0)) / 2; k = np.clip((3.6 - s.H[:, 0]) / 2.4, 0, 1) * s.w[:, 0]
        s.H[:, 1:] += (s.H - s.mid)[:, 1:] * (np.array(WRISTS) - 1) * k[:, None]
        o = (s.H - s.mid)[e]; s.rim = o[np.argsort(np.arctan2(o[:, 1], o[:, 2]))]; s.H[e] -= o * [0, .2, .2] + [1, 0, 0]

    def turns(s, p):
        """The 16 bones' own turns for a pose, in the hand frame (row vectors are not used: v' = M v)."""
        out = [np.eye(3)]
        for k, ch in CHAIN.items():
            d = unit(s.J[ch[2 if k == 'thumb' else 3]] - s.J[ch[0]]) if k != 'thumb' else unit(s.J[ch[3]] - s.J[ch[0]])
            a = np.cross(d, [0, 0, 1.0]); a = a if np.cross(a, d)[2] > 0 else -a
            v = p[k]
            if k == 'thumb':
                r = np.array(v[:3], float); base = turn(r, np.linalg.norm(r)); rest = v[3:5]
            else:
                base = turn([0, 0, 1], v[3]) @ turn(a, v[0]); rest = v[1:3]
            out += [base, turn(a, rest[0]), turn(a, rest[1])]
        return out

    def skin(s, p):
        R, O = [], []
        for i, m in enumerate(s.turns(p)):
            if i == 0: R.append(m); O.append(np.zeros(3)); continue
            q = s.up[i]; R.append(R[q] @ m); O.append(O[q] + R[q] @ (s.at[i] - s.at[q]))
        return np.einsum('pb,bpi->pi', s.w, np.stack([(s.H - s.at[i]) @ R[i].T + O[i] for i in range(16)]))


def blend(g, t):
    """The left hand: g = grip (middle, ring, little), t = trigger (index), 0 to 1. The thumb closes last, over the fingers."""
    out = {}
    for k in CHAIN:
        a, b = (g * g, t * t) if k == 'thumb' else (g, t)
        c = [np.array(x[k], float) for x in (OPEN, GRIP, PINCH, FIST)]
        out[k] = (c[0] * (1 - a) + c[1] * a) * (1 - b) + (c[2] * (1 - a) + c[3] * a) * b
    return out


def poses():
    """One animation: STEPS rows (grip) of STEPS frames (trigger) for the left hand, then the right hand on the wand."""
    s = np.linspace(0, 1, STEPS)
    return [blend(g, t) for g in s for t in s] + [WAND]


def wand_dir():
    a, b = np.radians(WAND_SIDE), np.radians(WAND_UP); return np.array([np.cos(a) * np.cos(b), np.sin(a) * np.cos(b), np.sin(b)])


def to_controller():
    """Hand frame -> controller frame (rows are the controller's axes): the wand points ahead, the palm faces left."""
    x = wand_dir(); y = -unit(np.array([0, 0, 1.0]) - x * x[2]); return np.stack([x, y, np.cross(x, y)])


def wand_gap(q):
    """Distance of hand-frame points to the wand's surface (WandMesh: 19.9 long, radius .57 at the handle, .28 at the tip)."""
    v = q - WAND_AT; t = v @ wand_dir(); r = np.linalg.norm(v - np.outer(t, wand_dir()), axis=1)
    return np.where(t < -WAND_BACK, 9, r - WAND_THIN * (.57 - .29 * np.clip((t + WAND_BACK) / 19.9, 0, 1)))


def check(h):
    gap = wand_gap(h.skin(WAND))
    palm = h.w[:, 0] > .5                                          # a pressed palm gives 4 mm, a fingertip 2.5 mm
    assert gap[palm].min() > -.26 and gap[~palm].min() > -.15, 'the wand goes through the hand'
    for a, k in enumerate(CHAIN):
        if k != 'little': assert gap[h.w[:, 1 + 3 * a:4 + 3 * a].sum(1) > .6].min() < .1, k + ' does not touch the wand'
    assert np.allclose(h.skin(dict.fromkeys(CHAIN, (0,) * 5)), h.H), 'the rest pose moves the mesh'
    for a in range(0, 360, 45):          # VRLink.PlaceHand bends the wrist up to 40 degrees
        q = h.H[h.H[:, 0] < .2] @ turn((0, np.cos(np.radians(a)), np.sin(np.radians(a))), 40).T - h.mid; r = np.linalg.norm(q[:, 1:], axis=1)
        o = np.argsort(b := np.arctan2(h.rim[:, 1], h.rim[:, 2])); full = np.interp(np.arctan2(q[:, 1], q[:, 2]), b[o], np.linalg.norm(h.rim[o, 1:], axis=1), period=2 * np.pi)
        assert (r < full * np.interp(q[:, 0] + h.mid[0], *np.array(FOREARM[::-1]).T) + .12).all(), 'a bent wrist shows a hole'
    assert np.isclose(np.linalg.det(to_controller() @ h.frame), 1), 'the hand would be mirrored'
    assert np.isclose(WAND_X - WAND_BACK, -8.5), 'change the 8.5 in VRLink.UpdateView too'


def write_mesh(h, path, P, faces, uv, bones, w):
    """P in the game's space; faces by point, uv per face corner; bones: (name, parent, place under the parent)."""
    wedge = {}
    rows = [[wedge.setdefault((int(p), round(float(u), 6), round(float(v), 6)), len(wedge)) for p, (u, v) in zip(f, t)] + [0, 0, 0]
            for f, t in zip(faces, uv)]
    out = dict(h.c)
    for k, v in ((b'PNTS0000', [list(map(float, p * FLIP)) for p in P]), (b'VTXW0000', [[p, 0, u, v, 0, 0, 0] for p, u, v in wedge]),
                 (b'FACE0000', rows), (b'REFSKELT', bone_rows(bones)),
                 (b'RAWWEIGHTS', [[float(x), i, b] for i, r in enumerate(w) for b, x in enumerate(r / r[r > .02].sum()) if r[b] > .02])):
        out[k] = (*h.c[k][:2], v)
    psk.write(path, out)


def bone_rows(bones):
    n = [sum(1 for j, b in enumerate(bones) if j and b[1] == i) for i in range(len(bones))]
    return [[name.encode().ljust(64, b'\0'), 0, n[i], up, 0.0, 0.0, 0.0, 1.0, *map(float, at * FLIP), 0.0, 1.0, 1.0, 1.0]
            for i, (name, up, at) in enumerate(bones)]


def volume(P, faces): return np.einsum('ij,ij->', P[faces[:, 0]], np.cross(P[faces[:, 1]], P[faces[:, 2]])) / 6


def sleeve(h):
    """The robe's sleeve in its own frame: origin at the wrist, X to the hand along the forearm, its long lower lip down.
    Closed at the elbow, over the wrist at the other end, with a forearm inside as thick as the hand's own wrist."""
    p = h.pts - h.wrist; P = np.stack([p[:, 1] - 1.6, (-p[:, 2] + .5) * .84, (-p[:, 0] + .4) * .84], 1); F, U = h.sleeve
    edge = {}
    for f, u in zip(F, U):
        for i in range(3): edge[f[i], f[(i + 1) % 3]] = u[i], u[(i + 1) % 3]
    rim = [e for e in edge if e[::-1] not in edge and max(P[e[0]][0], P[e[1]][0]) < -7]
    assert rim, 'no open edge at the elbow'
    end = np.mean([edge[e][0] for e in rim], 0); P = np.vstack([P, P[[a for a, _ in rim]].mean(0)])
    F = np.vstack([F, [(b, a, len(P) - 1) for a, b in rim]]); U = np.vstack([U, [(edge[e][1], edge[e][0], end) for e in rim]])
    # The forearm: a round end inside the hand, so a bent wrist stays closed, then a little way back. Its colour is the plain skin of the wrist.
    N = len(h.rim); q = []
    for x, r in FOREARM:
        y, z = (h.mid + h.rim * r)[:, 1:].T; q.append(np.stack([np.full(N, float(x)), -z, y], 1))
    q = np.vstack(q); f = np.array([t for j in range(len(FOREARM) - 1) for k in range(N) for a, b in ((j * N + k, j * N + (k + 1) % N),)
                                    for t in ((a, b, a + N), (b, b + N, a + N))])
    if volume(q, f) * volume(h.H, h.faces) < 0: f = f[:, ::-1]
    skin = h.uv[h.H[h.faces][:, :, 0] < 1].mean(0)
    return np.vstack([P, q]), np.vstack([F, f + len(P)]), np.vstack([U, np.broadcast_to(skin, (len(f), 3, 2))])

def build(h, out):
    M = to_controller(); place = np.array([WAND_X, 0, 0]) - M @ WAND_AT; at = h.at @ M.T
    bones = [('Hand', 0, place)] + [(f'{k}{i + 1}', h.up[n], at[n] - at[h.up[n]]) for n, (k, i) in enumerate(h.keep[1:], 1)]
    write_mesh(h, out / 'VRHand.psk', h.H @ M.T + place, h.faces, h.uv, bones, h.w)
    keys = []
    for p in poses():
        for i, m in enumerate(h.turns(p)):
            r = np.diag(FLIP) @ M @ m @ M.T @ np.diag(FLIP) if i else np.eye(3)
            keys.append([*map(float, bones[i][2] * FLIP), *map(float, quat(r.T)), 1.0])
    psk.write_anim(out / 'VRHand.psa', 'Hand', bone_rows(bones), keys)
    P, F, U = sleeve(h); write_mesh(h, out / 'VRSleeve.psk', P, F, U, [('Sleeve', 0, np.zeros(3))], np.ones((len(P), 1)))
    print('wrist joint in the controller frame', place.round(2), 'hand forward', M[:, 0].round(3), 'thumbward', M[:, 1].round(3))


if __name__ == '__main__':
    h = Hand(); check(h)
    out = HERE.parents[1] / 'HP2Controls' / 'Models'
    build(h, out); print('wrote VRHand.psk, VRHand.psa and VRSleeve.psk to', out)