"""Minimal PSK (Unreal skeletal mesh) reader/writer: points, wedges, faces, materials, bones, weights."""
import struct

HEAD = struct.Struct('<20sIII')
FORMATS = {
    b'PNTS0000': '<3f',
    b'VTXW0000': '<HHffBBH',
    b'FACE0000': '<HHHBBI',
    b'MATT0000': '<64sIIiIii',
    b'REFSKELT': '<64sIii4f3f4f',
    b'RAWWEIGHTS': '<fii',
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
