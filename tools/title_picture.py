#!/usr/bin/env python3
"""The title picture of a PK3 made for ZDoom, for tools/pack_map.py --title: 320 x 200, in Doom format and the colours of the game.

    python3 tools/title_picture.py big.pk3 doom2.wad title.lmp [--left 125]

It is wider than our screen (560 x 200, pixels taller than wide): this keeps its height and its proportions, from the column --left on. (Needs PIL.)
"""
import argparse
import io
import zipfile

from PIL import Image

from udmf_to_iwad import Picture, read_wad

ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
for name in 'pk3', 'game', 'out':
    ap.add_argument(name)
ap.add_argument('--left', type=int, default=125)
a = ap.parse_args()
im = Image.open(io.BytesIO(zipfile.ZipFile(a.pk3).read('GRAPHICS/TITLEPIC'))).convert('RGB')
wide = round(im.height * 1.2 * 1.6)
im = im.crop((a.left, 0, a.left + wide, im.height)).resize((320, 200), Image.LANCZOS)
colours = Image.new('P', (1, 1))
colours.putpalette(dict(read_wad(a.game))['PLAYPAL'][:768])
open(a.out, 'wb').write(Picture(320, 200, list(im.quantize(palette=colours, dither=Image.Dither.FLOYDSTEINBERG).tobytes())).patch())
