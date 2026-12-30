"""Minimal PSK (Unreal skeletal mesh) reader/writer: points, wedges, faces, materials, bones, weights. And a PSA writer."""
import struct

HEAD = struct.Struct('<20sIII')
FORMATS = {
    b'PNTS0000': '<3f',
    b'VTXW0000': '<HHffBBH',
    b'FACE0000': '<HHHBBI',
    b'MATT0000': '<64sIIiIii',
    b'REFSKELT': '<64sIii4f3f4f',
    b'RAWWEIGHTS': '<fii',
    b'BONENAMES': '<64sIii4f3f4f',
    b'ANIMINFO': '<64s64s4i3f3i',
    b'ANIMKEYS': '<3f4ff',
}


def read(path):
    data = open(path, 'rb').read()
    out, pos = {}, 0
    while pos + HEAD.size <= len(data):
        cid, flags, size, count = HEAD.unpack_from(data, pos)
        cid = cid.rstrip(b'\0')
        pos += HEAD.size
        fmt = FORMATS.get(cid)
        rows = []
        if fmt:
            assert struct.calcsize(fmt) == size, (cid, size)
            rows = [list(struct.unpack_from(fmt, data, pos + i * size)) for i in range(count)]
        out[cid] = (flags, size, rows)
        pos += size * count
    return out


def write(path, chunks):
    with open(path, 'wb') as f:
        for cid, (flags, size, rows) in chunks.items():
            f.write(HEAD.pack(cid, flags, size, len(rows)))
            fmt = FORMATS.get(cid)
            for r in rows:
                f.write(struct.pack(fmt, *r))


def write_anim(path, name, bones, keys):
    """One sequence. keys: x, y, z, then the turn (x, y, z, w) and the time of every bone, frame after frame."""
    n = len(keys) // len(bones)
    info = [name.encode(), b'None', len(bones), 0, 0, len(keys), 1.0, float(n), 30.0, 0, 0, n]
    size = {k: struct.calcsize(FORMATS[k]) for k in FORMATS}
    write(path, {b'ANIMHEAD': (0x1e83b9, 0, []), b'BONENAMES': (0x1e83b9, size[b'BONENAMES'], bones),
                 b'ANIMINFO': (0x1e83b9, size[b'ANIMINFO'], [info]), b'ANIMKEYS': (0x1e83b9, size[b'ANIMKEYS'], keys)})
