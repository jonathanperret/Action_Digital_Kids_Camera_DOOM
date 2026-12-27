#!/usr/bin/env python3
"""A map of a Doom WAD as one that tools/udmf_to_iwad.py can put beside others: python3 -I tools/doom_to_udmf.py doom2.wad MAP02 out.map.wad

Its specials are Doom's own, which are not zdoom's: they go in keys of their own (doomspecial, doomtag) that the converter copies."""
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
from udmf_to_iwad import MAPLUMPS, read_wad       # noqa: E402

LINE = {1: 'blocking', 2: 'blockmonsters', 8: 'dontpegtop', 16: 'dontpegbottom', 32: 'secret', 128: 'dontdraw'}


def main(wad, name, out):
    lumps = read_wad(wad)
    at = next(i for i, (n, _) in enumerate(lumps) if n == name)
    m = dict(lumps[at + 1:at + 11])
    assert set(m) == set(MAPLUMPS)
    text = lambda b: '"' + (b.split(b'\0')[0].decode('latin1').upper() or '-') + '"'
    blocks = []
    for x, y, angle, kind, flags in struct.iter_unpack('<hhHHH', m['THINGS']):
        on = {'skill1': flags & 1, 'skill2': flags & 1, 'skill3': flags & 2, 'skill4': flags & 4, 'skill5': flags & 4, 'ambush': flags & 8, 'single': not flags & 16}
        blocks.append(('thing', {'x': x, 'y': y, 'angle': angle, 'type': kind, **{k: 'true' for k, v in on.items() if v}}))
    for v1, v2, flags, special, tag, front, back in struct.iter_unpack('<7H', m['LINEDEFS']):
        blocks.append(('linedef', {'v1': v1, 'v2': v2, 'sidefront': front, **({'sideback': back} if back != 0xffff else {}), 'doomspecial': special, 'doomtag': tag,
                                   **{k: 'true' for bit, k in LINE.items() if flags & bit}}))
    for x, y, top, bottom, mid, sector in struct.iter_unpack('<hh8s8s8sH', m['SIDEDEFS']):
        blocks.append(('sidedef', {'offsetx': x, 'offsety': y, 'texturetop': text(top), 'texturebottom': text(bottom), 'texturemiddle': text(mid), 'sector': sector}))
    for x, y in struct.iter_unpack('<hh', m['VERTEXES']):
        blocks.append(('vertex', {'x': x, 'y': y}))
    for floor, ceiling, f, c, light, special, tag in struct.iter_unpack('<hh8s8shHH', m['SECTORS']):
        blocks.append(('sector', {'heightfloor': floor, 'heightceiling': ceiling, 'texturefloor': text(f), 'textureceiling': text(c), 'lightlevel': light, 'doomspecial': special, 'id': tag}))
    body = ''.join(f'{kind}\n{{\n' + ''.join(f'{k} = {v};\n' for k, v in b.items()) + '}\n' for kind, b in blocks).encode('latin1')
    names = [('MAP01', b''), ('TEXTMAP', body), ('ENDMAP', b'')]
    table, data = b'', b''
    for n, b in names:
        table += struct.pack('<ii8s', 12 + len(data), len(b), n.encode())
        data += b
    Path(out).write_bytes(struct.pack('<4sii', b'PWAD', len(names), 12 + len(data)) + data + table)


if __name__ == '__main__':
    main(*sys.argv[1:])
